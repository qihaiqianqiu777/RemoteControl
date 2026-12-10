#pragma once

#include <vector>

extern "C"
{
#include <libswscale/swscale.h>
}

// 编码前把 BGRA 缩小到偶数尺寸。观看端看到的是缩小后的画面，
// 鼠标坐标仍按采集分辨率换算。
class BgraScaler
{
public:
    ~BgraScaler()
    {
        if (ctx_ != nullptr)
        {
            sws_freeContext(ctx_);
        }
    }

    BgraScaler(const BgraScaler &) = delete;
    BgraScaler &operator=(const BgraScaler &) = delete;
    BgraScaler() = default;

    bool scale(
        const unsigned char *src,
        int srcWidth,
        int srcHeight,
        int dstWidth,
        int dstHeight,
        std::vector<unsigned char> &dst)
    {
        if (src == nullptr || srcWidth <= 0 || srcHeight <= 0 || dstWidth <= 0 || dstHeight <= 0)
        {
            return false;
        }
        if (ctx_ == nullptr || srcWidth != srcWidth_ || srcHeight != srcHeight_ || dstWidth != dstWidth_ || dstHeight != dstHeight_)
        {
            if (ctx_ != nullptr)
            {
                sws_freeContext(ctx_);
            }
            ctx_ = sws_getContext(
                srcWidth,
                srcHeight,
                AV_PIX_FMT_BGRA,
                dstWidth,
                dstHeight,
                AV_PIX_FMT_BGRA,
                SWS_BILINEAR,
                nullptr,
                nullptr,
                nullptr);
            srcWidth_ = srcWidth;
            srcHeight_ = srcHeight;
            dstWidth_ = dstWidth;
            dstHeight_ = dstHeight;
        }
        if (ctx_ == nullptr)
        {
            return false;
        }

        dst.resize(static_cast<std::size_t>(dstWidth) * static_cast<std::size_t>(dstHeight) * 4);
        const uint8_t *srcSlice[1] = {src};
        int srcStride[1] = {srcWidth * 4};
        uint8_t *dstSlice[1] = {dst.data()};
        int dstStride[1] = {dstWidth * 4};
        sws_scale(ctx_, srcSlice, srcStride, 0, srcHeight, dstSlice, dstStride);
        return true;
    }

private:
    SwsContext *ctx_ = nullptr;
    int srcWidth_ = 0;
    int srcHeight_ = 0;
    int dstWidth_ = 0;
    int dstHeight_ = 0;
};
