#pragma once

#include <algorithm>
#include <cstdlib>
#include <vector>
#include <memory>
#include <iostream>
#include <string>
#include <cstdint>

#include "log.hpp"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/opt.h>
#include <libavutil/error.h>
#include <libswscale/swscale.h>
}

inline std::string ffmpegErrorToString(int err)
{
    char buffer[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(err, buffer, sizeof(buffer));
    return std::string(buffer);
}

struct AVCodecContextDeleter
{
    void operator()(AVCodecContext *p) const
    {
        if (p)
        {
            avcodec_free_context(&p);
        }
    }
};

struct AVFrameDeleter
{
    void operator()(AVFrame *p) const
    {
        if (p)
        {
            av_frame_free(&p);
        }
    }
};

struct AVPacketDeleter
{
    void operator()(AVPacket *p) const
    {
        if (p)
        {
            av_packet_free(&p);
        }
    }
};

struct SwsContextDeleter
{
    void operator()(SwsContext *p) const
    {
        if (p)
        {
            sws_freeContext(p);
        }
    }
};

struct EncodedPacket
{
    std::vector<char> data;
    int64_t pts = 0;
    int timeBaseNum = 1;
    int timeBaseDen = 1;
    bool keyframe = false;
};

// 低延迟 H.264 编码器：
// - 优先探测硬件编码（NVENC / QSV / AMF），打开失败自动无缝回退到 libx264。
// - 支持源分辨率 -> 目标编码分辨率一步 sws_scale（合并缩放与色彩转换）。
// - 开启 VBV-ABR，支持运行期热更新码率而不重建编码器、不强插 IDR。
// - 输出 Annex B，每个 IDR 自带 SPS/PPS，新观看端随时可接入。
class H264Encoder
{
public:
    H264Encoder() = default;

    ~H264Encoder()
    {
        cleanup();
    }

    H264Encoder(const H264Encoder &) = delete;
    H264Encoder &operator=(const H264Encoder &) = delete;

    bool init(int width, int height, int fps, int bitrate, bool preferHardware = true, int inputWidth = 0, int inputHeight = 0)
    {
        cleanup();

        if (width <= 0 || height <= 0 || fps <= 0 || bitrate <= 0)
        {
            LogLine(LogLevel::Error) << "invalid encoder params" << std::endl;
            return false;
        }

        this->width = width;
        this->height = height;
        this->srcWidth = inputWidth > 0 ? inputWidth : width;
        this->srcHeight = inputHeight > 0 ? inputHeight : height;
        this->fps = fps;
        this->pts = 0;
        this->preferHardware = preferHardware;

        std::vector<std::string> candidates;
        if (preferHardware)
        {
            candidates.push_back("h264_nvenc");
            candidates.push_back("h264_qsv");
#ifdef _WIN32
            candidates.push_back("h264_amf");
#endif
        }
        candidates.push_back("libx264");

        bool opened = false;
        for (const std::string &name : candidates)
        {
            const AVCodec *codec = avcodec_find_encoder_by_name(name.c_str());
            if (!codec)
            {
                continue;
            }
            if (tryOpenCodec(codec, width, height, fps, bitrate))
            {
                opened = true;
                break;
            }
            LogLine(LogLevel::Info) << "encoder unavailable, falling back: " << name << std::endl;
        }

        if (!opened)
        {
            const AVCodec *fallback = avcodec_find_encoder(AV_CODEC_ID_H264);
            if (!fallback || !tryOpenCodec(fallback, width, height, fps, bitrate))
            {
                LogLine(LogLevel::Error) << "no usable H.264 encoder found" << std::endl;
                cleanup();
                return false;
            }
        }

        frame.reset(av_frame_alloc());
        if (!frame)
        {
            LogLine(LogLevel::Error) << "av_frame_alloc failed" << std::endl;
            cleanup();
            return false;
        }

        frame->format = codecCtx->pix_fmt;
        frame->width = width;
        frame->height = height;

        int ret = av_frame_get_buffer(frame.get(), 32);
        if (ret < 0)
        {
            LogLine(LogLevel::Error) << "av_frame_get_buffer failed: "
                                     << ffmpegErrorToString(ret) << std::endl;
            cleanup();
            return false;
        }

        packet.reset(av_packet_alloc());
        if (!packet)
        {
            LogLine(LogLevel::Error) << "av_packet_alloc failed" << std::endl;
            cleanup();
            return false;
        }

        // 一步完成 BGRA 缩放 + 色彩空间转换（NV12 / YUV420P）
        swsCtx.reset(
            sws_getContext(
                srcWidth,
                srcHeight,
                AV_PIX_FMT_BGRA,
                width,
                height,
                codecCtx->pix_fmt,
                SWS_FAST_BILINEAR,
                nullptr,
                nullptr,
                nullptr));

        if (!swsCtx)
        {
            LogLine(LogLevel::Error) << "sws_getContext failed" << std::endl;
            cleanup();
            return false;
        }

        initialized = true;

        LogLine(LogLevel::Info) << "H264Encoder init success [" << activeCodecName << "]: "
                                << srcWidth << "x" << srcHeight << " -> "
                                << width << "x" << height
                                << ", fps=" << fps
                                << ", bitrate=" << currentBitrate
                                << std::endl;

        return true;
    }

    bool setBitrate(int newBitrate)
    {
        if (!initialized || !codecCtx)
        {
            return false;
        }

        newBitrate = std::max(100000, std::min(50000000, newBitrate));
        if (newBitrate == currentBitrate)
        {
            return true;
        }

        const int diff = std::abs(newBitrate - currentBitrate);
        if (diff < 50000 && diff * 20 < currentBitrate)
        {
            return true;
        }

        if (supportsHotBitrate)
        {
            applyBitrateParams(newBitrate);
            LogLine(LogLevel::Info) << "H264Encoder dynamic bitrate updated (hot, "
                                    << activeCodecName << "): " << currentBitrate << std::endl;
            return true;
        }

        if (diff * 100 < currentBitrate * 15)
        {
            return true;
        }

        LogLine(LogLevel::Info) << "H264Encoder fallback reinit for bitrate: "
                                << newBitrate << std::endl;
        return init(width, height, fps, newBitrate, preferHardware, srcWidth, srcHeight);
    }

    int getBitrate() const
    {
        return currentBitrate;
    }

    const std::string &encoderName() const
    {
        return activeCodecName;
    }

    void requestKeyframe()
    {
        forceIdr = true;
    }

    bool encodeBgraFrame(
        const std::vector<unsigned char> &bgraPixels,
        std::vector<EncodedPacket> &outPackets)
    {
        outPackets.clear();

        if (!initialized)
        {
            LogLine(LogLevel::Error) << "encoder not initialized" << std::endl;
            return false;
        }

        const int bytesPerPixel = 4;
        const int srcStride = srcWidth * bytesPerPixel;
        const std::size_t srcSize = static_cast<std::size_t>(srcStride) * static_cast<std::size_t>(srcHeight);

        if (bgraPixels.size() < srcSize)
        {
            LogLine(LogLevel::Error) << "bgraPixels size invalid" << std::endl;
            return false;
        }

        int ret = av_frame_make_writable(frame.get());
        if (ret < 0)
        {
            LogLine(LogLevel::Error) << "av_frame_make_writable failed: "
                                     << ffmpegErrorToString(ret) << std::endl;
            return false;
        }

        const uint8_t *srcData[1] = {reinterpret_cast<const uint8_t *>(bgraPixels.data())};
        int srcLinesize[1] = {srcStride};

        sws_scale(
            swsCtx.get(),
            srcData,
            srcLinesize,
            0,
            srcHeight,
            frame->data,
            frame->linesize);

        frame->pts = pts++;
        frame->pict_type = AV_PICTURE_TYPE_NONE;
#if defined(AV_FRAME_FLAG_KEY)
        frame->flags &= ~AV_FRAME_FLAG_KEY;
#else
        frame->key_frame = 0;
#endif
        const bool wantIdr = forceIdr;
        if (wantIdr)
        {
            frame->pict_type = AV_PICTURE_TYPE_I;
#if defined(AV_FRAME_FLAG_KEY)
            frame->flags |= AV_FRAME_FLAG_KEY;
#else
            frame->key_frame = 1;
#endif
        }

        ret = avcodec_send_frame(codecCtx.get(), frame.get());
        if (ret < 0)
        {
            LogLine(LogLevel::Error) << "avcodec_send_frame failed: "
                                     << ffmpegErrorToString(ret) << std::endl;
            return false;
        }

        while (true)
        {
            ret = avcodec_receive_packet(codecCtx.get(), packet.get());
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
            {
                break;
            }
            if (ret < 0)
            {
                LogLine(LogLevel::Error) << "avcodec_receive_packet failed: "
                                         << ffmpegErrorToString(ret) << std::endl;
                return false;
            }

            EncodedPacket encoded;
            encoded.data.assign(
                reinterpret_cast<char *>(packet->data),
                reinterpret_cast<char *>(packet->data) + packet->size);
            encoded.pts = packet->pts >= 0 ? packet->pts : frame->pts;
            encoded.timeBaseNum = 1;
            encoded.timeBaseDen = fps > 0 ? fps : 1;
            encoded.keyframe = wantIdr || ((packet->flags & AV_PKT_FLAG_KEY) != 0);
            outPackets.push_back(std::move(encoded));

            av_packet_unref(packet.get());
        }

        if (wantIdr)
        {
            forceIdr = false;
        }

        return true;
    }

    void cleanup()
    {
        swsCtx.reset();
        packet.reset();
        frame.reset();
        codecCtx.reset();

        width = 0;
        height = 0;
        srcWidth = 0;
        srcHeight = 0;
        fps = 0;
        currentBitrate = 0;
        supportsHotBitrate = false;
        activeCodecName.clear();
        pts = 0;
        forceIdr = true;
        initialized = false;
    }

    bool isInitialized() const
    {
        return initialized;
    }

private:
    bool tryOpenCodec(const AVCodec *codec, int w, int h, int targetFps, int bitrate)
    {
        std::unique_ptr<AVCodecContext, AVCodecContextDeleter> ctx(avcodec_alloc_context3(codec));
        if (!ctx)
        {
            return false;
        }

        const std::string name = codec->name ? codec->name : "";
        const bool isNvenc = (name == "h264_nvenc");
        const bool isQsv = (name == "h264_qsv");
        const bool isAmf = (name == "h264_amf");
        const bool isX264 = (name == "libx264");

        ctx->width = w;
        ctx->height = h;
        ctx->pix_fmt = (isNvenc || isQsv || isAmf) ? AV_PIX_FMT_NV12 : AV_PIX_FMT_YUV420P;
        ctx->time_base = AVRational{1, targetFps};
        ctx->framerate = AVRational{targetFps, 1};
        ctx->gop_size = std::max(targetFps * 5, 30);
        ctx->max_b_frames = 0;
        ctx->flags &= ~AV_CODEC_FLAG_GLOBAL_HEADER;

        ctx->bit_rate = bitrate;
        ctx->rc_max_rate = static_cast<int64_t>(bitrate) * 6 / 5;
        ctx->rc_buffer_size = std::max(bitrate / 2, 100000);

        const auto setOpt = [&](const char *optName, const char *optVal)
        {
            if (av_opt_find(ctx->priv_data, optName, nullptr, 0, AV_OPT_SEARCH_CHILDREN) == nullptr)
            {
                return;
            }
            av_opt_set(ctx->priv_data, optName, optVal, 0);
        };

        if (isNvenc)
        {
            setOpt("preset", "p1");
            setOpt("tune", "ull");
            setOpt("rc", "cbr");
            setOpt("zerolatency", "1");
            setOpt("delay", "0");
            setOpt("forced-idr", "1");
            setOpt("repeat-headers", "1");
        }
        else if (isQsv)
        {
            setOpt("preset", "veryfast");
            setOpt("async_depth", "1");
            setOpt("forced_idr", "1");
            setOpt("repeat_pps", "1");
        }
        else if (isAmf)
        {
            setOpt("usage", "ultralowlatency");
            setOpt("quality", "speed");
            setOpt("rc", "cbr");
            setOpt("header_insertion_mode", "idr");
        }
        else if (isX264)
        {
            setOpt("preset", "ultrafast");
            setOpt("tune", "zerolatency");
            setOpt("profile", "baseline");
            setOpt("annexb", "1");
            setOpt("forced-idr", "1");
            setOpt("x264-params", "repeat-headers=1");
        }

        const int ret = avcodec_open2(ctx.get(), codec, nullptr);
        if (ret < 0)
        {
            LogLine(LogLevel::Debug) << "avcodec_open2 failed for " << name << ": "
                                     << ffmpegErrorToString(ret) << std::endl;
            return false;
        }

        codecCtx = std::move(ctx);
        activeCodecName = name;
        currentBitrate = bitrate;
        supportsHotBitrate = (isX264 || isNvenc || isAmf);
        return true;
    }

    void applyBitrateParams(int bitrate)
    {
        currentBitrate = bitrate;
        codecCtx->bit_rate = bitrate;
        codecCtx->rc_max_rate = static_cast<int64_t>(bitrate) * 6 / 5;
        codecCtx->rc_buffer_size = std::max(bitrate / 2, 100000);
    }

    std::unique_ptr<AVCodecContext, AVCodecContextDeleter> codecCtx;
    std::unique_ptr<AVFrame, AVFrameDeleter> frame;
    std::unique_ptr<AVPacket, AVPacketDeleter> packet;
    std::unique_ptr<SwsContext, SwsContextDeleter> swsCtx;

    int width = 0;
    int height = 0;
    int srcWidth = 0;
    int srcHeight = 0;
    int fps = 0;
    int currentBitrate = 0;
    bool preferHardware = true;
    bool supportsHotBitrate = false;
    std::string activeCodecName;

    int64_t pts = 0;
    bool forceIdr = true;

    bool initialized = false;
};
