#include "auth_session.hpp"
#include "config.hpp"
#include "dxgi_capture.hpp"
#include "h264_encoder.hpp"
#include "log.hpp"
#include "socket_utils.hpp"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <string>
#include <thread>

namespace
{

bool sendHeartbeat(SOCKET clientSock, std::chrono::steady_clock::time_point &lastSend, std::chrono::milliseconds interval)
{
    const auto now = std::chrono::steady_clock::now();
    if (now - lastSend < interval)
    {
        return true;
    }

    if (!SocketUtils::sendPacket(clientSock, CMD_HEARTBEAT, {}))
    {
        return false;
    }

    lastSend = now;
    return true;
}

// 一个已认证客户端的采集、编码、发送。
// 断开或发送失败只结束这次会话，进程回到 accept。
bool serveClient(SOCKET clientSock, DxgiCapture &capture, const AppConfig &config)
{
    H264Encoder encoder;
    if (!encoder.init(capture.getWidth(), capture.getHeight(), config.fps, config.bitrate))
    {
        Log::error("encoder init failed");
        return false;
    }
    encoder.requestKeyframe();

    const auto frameInterval = std::chrono::milliseconds(std::max(1, 1000 / config.fps));
    // 桌面静止时 AcquireNextFrame 最多堵 1 秒。心跳按 1 秒补一包，
    // 客户端超时最短 3 秒，静止画面也不会被收包超时拆掉。
    const auto heartbeatEvery = std::chrono::milliseconds(1000);
    auto lastSend = std::chrono::steady_clock::now();

    while (true)
    {
        const auto frameStart = std::chrono::steady_clock::now();

        std::vector<unsigned char> pixels;
        const CaptureStatus status = capture.captureFrame(pixels);

        if (status == CaptureStatus::Error)
        {
            Log::warn("capture error, reinitializing the cursor monitor");
            if (!capture.initByCursorMonitor() ||
                !encoder.init(capture.getWidth(), capture.getHeight(), config.fps, config.bitrate))
            {
                Log::error("capture or encoder reinit failed");
                if (!sendHeartbeat(clientSock, lastSend, heartbeatEvery))
                {
                    return false;
                }
            }
            else
            {
                encoder.requestKeyframe();
            }
        }
        else
        {
            const bool haveFrame = status == CaptureStatus::Frame && !pixels.empty();
            const bool black = haveFrame && capture.isBlackFrame(pixels);
            if (!haveFrame || black)
            {
                if (black)
                {
                    Log::debug("black frame, skip");
                }
                if (!sendHeartbeat(clientSock, lastSend, heartbeatEvery))
                {
                    return false;
                }
            }
            else
            {
                std::vector<EncodedPacket> packets;
                if (!encoder.encodeBgraFrame(pixels, packets))
                {
                    Log::error("encode failed");
                    return false;
                }

                if (packets.empty())
                {
                    if (!sendHeartbeat(clientSock, lastSend, heartbeatEvery))
                    {
                        return false;
                    }
                }

                for (const EncodedPacket &pkt : packets)
                {
                    const int32_t flags = pkt.keyframe ? Protocol::kVideoFlagKeyframe : 0;
                    const std::vector<char> body = Protocol::makeVideoBody(
                        pkt.pts,
                        pkt.timeBaseNum,
                        pkt.timeBaseDen,
                        flags,
                        pkt.data.data(),
                        pkt.data.size());

                    if (!SocketUtils::sendPacket(clientSock, CMD_VIDEO_PACKET, body))
                    {
                        Log::warn("send h264 packet failed");
                        return false;
                    }

                    lastSend = std::chrono::steady_clock::now();
                    Log::debug("h264 packet " + std::to_string(pkt.data.size()) + " bytes");
                }
            }
        }

        // 帧间隔扣掉本轮已经花掉的时间。
        // AcquireNextFrame 在桌面静止时自己会等，这里不再额外 Sleep(10)。
        // 采集线程就是唯一的生产者，没有另一个线程可以 notify，所以不用条件变量。
        const auto elapsed = std::chrono::steady_clock::now() - frameStart;
        if (elapsed < frameInterval)
        {
            std::this_thread::sleep_for(frameInterval - elapsed);
        }
    }
}

} // namespace

int main(int argc, char **argv)
{
    const AppConfig config = AppConfig::load(argc, argv);
    if (config.showHelp)
    {
        std::cout << AppConfig::helpText() << std::endl;
        return 0;
    }

    Log::configure(config.logLevel, config.logFile);

    if (!config.error.empty())
    {
        Log::error(config.error);
        return 1;
    }
    if (!config.hasSecret())
    {
        Log::error(AppConfig::missingSecretText());
        return 1;
    }

    if (!SocketUtils::init())
    {
        return 1;
    }

    const SOCKET listenSock = SocketUtils::createTcpSocket();
    if (listenSock == INVALID_SOCKET)
    {
        SocketUtils::cleanup();
        return 1;
    }

    if (!SocketUtils::bindAndListen(listenSock, config.port))
    {
        SocketUtils::closeSocket(listenSock);
        SocketUtils::cleanup();
        return 1;
    }

    Log::info("listening on 0.0.0.0:" + std::to_string(config.port));

    DxgiCapture capture;
    if (!capture.initByCursorMonitor())
    {
        Log::error("initByCursorMonitor failed");
        SocketUtils::closeSocket(listenSock);
        SocketUtils::cleanup();
        return 1;
    }

    Log::info("capture size: " + std::to_string(capture.getWidth()) + "x" + std::to_string(capture.getHeight()));

    // DXGI Desktop Duplication 同一个输出只能有一个消费者，编码器也保存着帧状态。
    // 所以同一时间只服务一个已经通过握手的客户端。它断开以后回到 accept，进程不退出。
    while (true)
    {
        Log::info("waiting for client");
        const SOCKET clientSock = SocketUtils::acceptClient(listenSock);
        if (clientSock == INVALID_SOCKET)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }

        SocketUtils::setRecvTimeout(clientSock, config.recvTimeoutMs);
        SocketUtils::setSendTimeout(clientSock, config.recvTimeoutMs);

        if (!AuthSession::authenticateServer(clientSock, config.secret))
        {
            SocketUtils::closeSocket(clientSock);
            continue;
        }

        Log::info("client authenticated");
        serveClient(clientSock, capture, config);
        SocketUtils::closeSocket(clientSock);
        Log::info("client session ended, back to accept");
    }

    return 0;
}
