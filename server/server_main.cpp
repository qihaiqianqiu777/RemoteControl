#include "auth_session.hpp"
#include "bgra_scale.hpp"
#include "config.hpp"
#include "h264_encoder.hpp"
#include "viewer_hub.hpp"
#include "log.hpp"
#include "net_discover.hpp"
#include "protocol.hpp"
#include "screen_capture.hpp"
#include "socket_utils.hpp"

#ifdef REMOTE_HAS_OPENSSL
#include "tls_io.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>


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
    if (!config.relayHost.empty() && config.room.empty())
    {
        Log::error("relay mode needs --room");
        return 1;
    }
    if (config.useTls && !config.relayHost.empty())
    {
        Log::error("--tls is only for direct connections, not --relay");
        return 1;
    }
    if (config.useTls && (config.tlsCert.empty() || config.tlsKey.empty()))
    {
        Log::error("--tls needs --tls-cert and --tls-key");
        return 1;
    }
#ifndef REMOTE_HAS_OPENSSL
    if (config.useTls)
    {
        Log::error("this build has no OpenSSL, so --tls is unavailable");
        return 1;
    }
#else
    if (config.useTls && !TlsIo::initServer(config.tlsCert, config.tlsKey))
    {
        return 1;
    }
#endif

    if (!SocketUtils::init())
    {
        return 1;
    }
    if (!injector.init())
    {
        Log::warn("remote input injector failed; video will still work");
    }

    SOCKET listenSock = INVALID_SOCKET;
    const bool wantListen = config.relayHost.empty() || config.advertiseDirect;
    if (wantListen)
    {
        listenSock = SocketUtils::createTcpSocket();
        if (listenSock == INVALID_SOCKET || !SocketUtils::bindAndListen(listenSock, config.port))
        {
            SocketUtils::closeSocket(listenSock);
            listenSock = INVALID_SOCKET;
            if (config.relayHost.empty())
            {
                SocketUtils::cleanup();
                return 1;
            }
            Log::warn("direct listen failed; continuing with relay only");
        }
        else
        {
            Log::info("listening on 0.0.0.0:" + std::to_string(config.port));
            const auto stun = NetDiscover::stunBinding(config.stunHost, config.stunPort, 2000);
            if (stun.ok)
            {
                Log::info("STUN saw this UDP query as " + stun.ip + ":" + std::to_string(stun.port) + " (not the TCP listen port)");
            }
            else
            {
                Log::info("STUN lookup failed for " + config.stunHost + ":" + std::to_string(config.stunPort));
            }
            const std::string gateway = NetDiscover::discoverGateway(1000);
            if (gateway.empty())
            {
                Log::info("UPnP IGD not found; listen port was not mapped");
            }
            else
            {
                Log::info("UPnP gateway " + gateway + " (port mapping is not applied automatically)");
            }
        }
    }
    if (!config.relayHost.empty())
    {
        Log::info("relay mode " + config.relayHost + ":" + std::to_string(config.relayPort) + " room " + config.room);
    }

    ScreenCapture capture;
    if (!capture.initByCursorMonitor())
    {
        Log::error("initByCursorMonitor failed");
        SocketUtils::closeSocket(listenSock);
        injector.shutdown();
        SocketUtils::cleanup();
        return 1;
    }

    int frameWidth = 0;
    int frameHeight = 0;
    outputSize(capture.getWidth(), capture.getHeight(), config.maxWidth, frameWidth, frameHeight);
    injector.setOrigin(capture.getOriginX(), capture.getOriginY());
    Log::info("capture size: " + std::to_string(capture.getWidth()) + "x" + std::to_string(capture.getHeight()) +
              " encode " + std::to_string(frameWidth) + "x" + std::to_string(frameHeight));

    H264Encoder encoder;
    int activeBitrate = config.bitrate;
    if (!encoder.init(frameWidth, frameHeight, config.fps, activeBitrate))
    {
        Log::error("encoder init failed");
        SocketUtils::closeSocket(listenSock);
        injector.shutdown();
        SocketUtils::cleanup();
        return 1;
    }

    const auto frameInterval = std::chrono::milliseconds(std::max(1, 1000 / config.fps));
    BgraScaler scaler;
    std::atomic<int> infoCaptureW{capture.getWidth()};
    std::atomic<int> infoCaptureH{capture.getHeight()};
    std::atomic<int> infoFrameW{frameWidth};
    std::atomic<int> infoFrameH{frameHeight};
    int slowStreak = 0;
    int fastStreak = 0;

    std::thread acceptThread([&]()
                             {
                                 if (!config.relayHost.empty())
                                 {
                                     std::thread([&]()
                                                 {
                                     const std::string candidate = config.advertiseDirect && listenSock != INVALID_SOCKET
                                                                       ? NetDiscover::primaryIPv4() + ":" + std::to_string(config.port)
                                                                       : std::string();
                                     while (true)
                                     {
                                         const SOCKET control = SocketUtils::createTcpSocket();
                                         if (control == INVALID_SOCKET ||
                                             !SocketUtils::connectToServer(control, config.relayHost.c_str(), config.relayPort) ||
                                             !sendRelayHello(control, 1, config.room, candidate, 0, false))
                                         {
                                             SocketUtils::closeSocket(control);
                                             std::this_thread::sleep_for(std::chrono::seconds(1));
                                             continue;
                                         }
                                         SocketUtils::setRecvTimeout(control, 0);
                                         Log::info("relay control connected");
                                         while (true)
                                         {
                                             Packet packet;
                                             if (!SocketUtils::recvPacket(control, packet))
                                             {
                                                 break;
                                             }
                                             if (packet.header.cmd != CMD_RELAY_ATTACH || packet.body.size() < 4)
                                             {
                                                 continue;
                                             }
                                             uint32_t session = 0;
                                             std::memcpy(&session, packet.body.data(), 4);
                                             std::thread([session, &config, &infoCaptureW, &infoCaptureH, &infoFrameW, &infoFrameH]()
                                                         {
                                                             const SOCKET data = SocketUtils::createTcpSocket();
                                                             if (data == INVALID_SOCKET ||
                                                                 !SocketUtils::connectToServer(data, config.relayHost.c_str(), config.relayPort) ||
                                                                 !sendRelayHello(data, 3, config.room, {}, session, true))
                                                             {
                                                                 SocketUtils::closeSocket(data);
                                                                 return;
                                                             }
                                                             auto viewer = std::make_shared<Viewer>();
                                                             viewer->sock = data;
                                                             if (!publishViewer(viewer, config, infoCaptureW.load(), infoCaptureH.load(), infoFrameW.load(), infoFrameH.load()))
                                                             {
                                                                 return;
                                                             }
                                                             receiveLoop(viewer);
                                                         })
                                                 .detach();
                                         }
                                         SocketUtils::closeSocket(control);
                                         Log::warn("relay control dropped, reconnecting");
                                         std::this_thread::sleep_for(std::chrono::seconds(1));
                                     }
                                                 })
                                         .detach();
                                 }

                                 if (listenSock == INVALID_SOCKET)
                                 {
                                     while (true)
                                     {
                                         std::this_thread::sleep_for(std::chrono::seconds(1));
                                     }
                                 }

                                 while (true)
                                 {
                                     const SOCKET sock = SocketUtils::acceptClient(listenSock);
                                     if (sock == INVALID_SOCKET)
                                     {
                                         std::this_thread::sleep_for(std::chrono::milliseconds(200));
                                         continue;
                                     }
                                     std::thread([sock, &config, &infoCaptureW, &infoCaptureH, &infoFrameW, &infoFrameH]()
                                                 {
#ifdef REMOTE_HAS_OPENSSL
                                                     if (config.useTls && !TlsIo::accept(sock))
                                                     {
                                                         SocketUtils::closeSocket(sock);
                                                         return;
                                                     }
#endif
                                                     auto viewer = std::make_shared<Viewer>();
                                                     viewer->sock = sock;
                                                     if (!publishViewer(viewer, config, infoCaptureW.load(), infoCaptureH.load(), infoFrameW.load(), infoFrameH.load()))
                                                     {
                                                         return;
                                                     }
                                                     receiveLoop(viewer);
                                                 })
                                         .detach();
                                 }
                             });
    acceptThread.detach();

    // 采集和编码只有一份。多个观看端共用同一路码流。
    // 编码器有自己的帧状态，Windows 上 DXGI 也只能有一个消费者，所以不给每个客户端单独抓屏。
    while (true)
    {
        if (!hasViewers())
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }

        const auto frameStart = std::chrono::steady_clock::now();
        injector.setOrigin(capture.getOriginX(), capture.getOriginY());

        std::vector<unsigned char> pixels;
        const CaptureStatus status = capture.captureFrame(pixels);
        if (status == CaptureStatus::Error)
        {
            Log::warn("capture error, reinitializing the cursor monitor");
            if (!capture.initByCursorMonitor())
            {
                Log::error("capture reinit failed");
                broadcast(CMD_HEARTBEAT, {});
                continue;
            }
            int newWidth = 0;
            int newHeight = 0;
            outputSize(capture.getWidth(), capture.getHeight(), config.maxWidth, newWidth, newHeight);
            frameWidth = newWidth;
            frameHeight = newHeight;
            infoCaptureW.store(capture.getWidth());
            infoCaptureH.store(capture.getHeight());
            infoFrameW.store(frameWidth);
            infoFrameH.store(frameHeight);
            encoder.init(frameWidth, frameHeight, config.fps, activeBitrate);
            broadcast(CMD_STREAM_INFO, streamInfoBody(capture.getWidth(), capture.getHeight(), frameWidth, frameHeight));
            continue;
        }

        const bool haveFrame = status == CaptureStatus::Frame && !pixels.empty() && !capture.isBlackFrame(pixels);
        if (!haveFrame)
        {
            broadcast(CMD_HEARTBEAT, {});
            const auto elapsed = std::chrono::steady_clock::now() - frameStart;
            if (elapsed < frameInterval)
            {
                std::this_thread::sleep_for(frameInterval - elapsed);
            }
            continue;
        }

        std::vector<unsigned char> frame;
        if (frameWidth == capture.getWidth() && frameHeight == capture.getHeight())
        {
            frame.swap(pixels);
        }
        else if (!scaler.scale(pixels.data(), capture.getWidth(), capture.getHeight(), frameWidth, frameHeight, frame))
        {
            Log::error("scale failed");
            continue;
        }

        const int ceiling = requestedBitrate.load() >= 100000 ? requestedBitrate.load() : config.bitrate;
        if (activeBitrate > ceiling)
        {
            activeBitrate = ceiling;
            encoder.init(frameWidth, frameHeight, config.fps, activeBitrate);
        }

        std::vector<EncodedPacket> packets;
        if (needKeyframe.exchange(false))
        {
            encoder.requestKeyframe();
        }
        if (!encoder.encodeBgraFrame(frame, packets))
        {
            Log::error("encode failed");
            continue;
        }

        const auto sendStart = std::chrono::steady_clock::now();
        for (const EncodedPacket &pkt : packets)
        {
            const int32_t flags = pkt.keyframe ? Protocol::kVideoFlagKeyframe : 0;
            broadcast(
                CMD_VIDEO_PACKET,
                Protocol::makeVideoBody(pkt.pts, pkt.timeBaseNum, pkt.timeBaseDen, flags, pkt.data.data(), pkt.data.size()));
        }
        const auto sendTime = std::chrono::steady_clock::now() - sendStart;
        if (sendTime > frameInterval)
        {
            ++slowStreak;
            fastStreak = 0;
        }
        else if (sendTime < frameInterval / 2)
        {
            ++fastStreak;
            slowStreak = 0;
        }
        if (slowStreak >= 3 && activeBitrate > 200000)
        {
            activeBitrate = std::max(200000, activeBitrate * 3 / 4);
            slowStreak = 0;
            encoder.init(frameWidth, frameHeight, config.fps, activeBitrate);
            Log::info("congestion, bitrate " + std::to_string(activeBitrate));
        }
        else if (fastStreak >= 20 && activeBitrate < ceiling)
        {
            activeBitrate = std::min(ceiling, std::max(activeBitrate + 100000, activeBitrate * 5 / 4));
            fastStreak = 0;
            encoder.init(frameWidth, frameHeight, config.fps, activeBitrate);
            Log::info("link recovered, bitrate " + std::to_string(activeBitrate));
        }

        // 帧间隔扣掉本轮已经花掉的时间。没有客户端时上面已经在等，这里只补齐这一帧剩下的时间。
        const auto elapsed = std::chrono::steady_clock::now() - frameStart;
        if (elapsed < frameInterval)
        {
            std::this_thread::sleep_for(frameInterval - elapsed);
        }
    }
}
