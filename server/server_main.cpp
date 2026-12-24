#include "auth_session.hpp"
#include "config.hpp"
#include "h264_encoder.hpp"
#include "viewer_hub.hpp"
#include "win_tray.hpp"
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
    fileReceiver.setBaseDir(config.receiveDir);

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
    if (!encoder.init(frameWidth, frameHeight, config.fps, activeBitrate, config.hwEncode, capture.getWidth(), capture.getHeight()))
    {
        Log::error("encoder init failed");
        SocketUtils::closeSocket(listenSock);
        injector.shutdown();
        SocketUtils::cleanup();
        return 1;
    }

    std::atomic<bool> serverRunning{true};

    // Windows 托盘与开机自启（非 Windows 为空实现）
    WinServerTray tray;
    if (config.enableTray)
    {
        std::string summary = "端口 " + std::to_string(config.port) + " · 编码 " + encoder.encoderName();
        if (!config.relayHost.empty())
        {
            summary = "中继 " + config.relayHost + "/" + config.room + " · " + encoder.encoderName();
        }
        tray.start(
            summary,
            []() { return viewerCount(); },
            [&]() { serverRunning.store(false); });
    }

    // 剪贴板轮询线程：本机复制文本后自动同步到所有在线观看端
    std::thread clipboardThread([&serverRunning]() {
        while (serverRunning.load())
        {
            if (hasViewers())
            {
                std::string text;
                if (serverClipboard.pollLocalChange(text))
                {
                    broadcast(CMD_CLIPBOARD_TEXT, std::vector<char>(text.begin(), text.end()));
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
        }
    });

    const auto frameInterval = std::chrono::milliseconds(std::max(1, 1000 / config.fps));
    const auto heartbeatInterval = std::chrono::milliseconds(1500);
    auto lastHeartbeatTime = std::chrono::steady_clock::now();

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
                                     while (serverRunning.load())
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
                                         while (serverRunning.load())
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
                                     while (serverRunning.load())
                                     {
                                         std::this_thread::sleep_for(std::chrono::seconds(1));
                                     }
                                     return;
                                 }

                                 while (serverRunning.load())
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
    while (serverRunning.load())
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
                if (frameStart - lastHeartbeatTime >= heartbeatInterval)
                {
                    broadcast(CMD_HEARTBEAT, {});
                    lastHeartbeatTime = frameStart;
                }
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
            encoder.init(frameWidth, frameHeight, config.fps, activeBitrate, config.hwEncode, capture.getWidth(), capture.getHeight());
            broadcast(CMD_STREAM_INFO, streamInfoBody(capture.getWidth(), capture.getHeight(), frameWidth, frameHeight));
            continue;
        }

        const bool haveFrame = status == CaptureStatus::Frame && !pixels.empty() && !capture.isBlackFrame(pixels);
        if (!haveFrame)
        {
            // 静止画面按 1.5s 降频发送心跳，避免空跑刷包
            if (frameStart - lastHeartbeatTime >= heartbeatInterval)
            {
                broadcast(CMD_HEARTBEAT, {});
                lastHeartbeatTime = frameStart;
            }
            const auto elapsed = std::chrono::steady_clock::now() - frameStart;
            if (elapsed < frameInterval)
            {
                std::this_thread::sleep_for(frameInterval - elapsed);
            }
            continue;
        }

        const int ceiling = requestedBitrate.load() >= 100000 ? requestedBitrate.load() : config.bitrate;
        if (activeBitrate > ceiling)
        {
            activeBitrate = ceiling;
            encoder.setBitrate(activeBitrate);
        }

        std::vector<EncodedPacket> packets;
        if (needKeyframe.exchange(false))
        {
            encoder.requestKeyframe();
        }
        // 缩放与色彩转换已合并在 encoder 内部的 sws_scale 中一步完成
        if (!encoder.encodeBgraFrame(pixels, packets))
        {
            Log::error("encode failed");
            continue;
        }

        BroadcastStats aggStats;
        for (const EncodedPacket &pkt : packets)
        {
            const int32_t flags = pkt.keyframe ? Protocol::kVideoFlagKeyframe : 0;
            const BroadcastStats s = broadcastVideo(
                Protocol::makeVideoBody(pkt.pts, pkt.timeBaseNum, pkt.timeBaseDen, flags, pkt.data.data(), pkt.data.size()),
                pkt.keyframe);
            aggStats.activeViewers = std::max(aggStats.activeViewers, s.activeViewers);
            aggStats.congestedViewers = std::max(aggStats.congestedViewers, s.congestedViewers);
            aggStats.droppedViewers = std::max(aggStats.droppedViewers, s.droppedViewers);
            aggStats.maxQueueDepth = std::max(aggStats.maxQueueDepth, s.maxQueueDepth);
        }
        lastHeartbeatTime = frameStart;

        const bool congested = (aggStats.droppedViewers > 0) || (aggStats.congestedViewers > 0);
        if (congested)
        {
            ++slowStreak;
            fastStreak = 0;
        }
        else if (aggStats.activeViewers > 0 && aggStats.maxQueueDepth <= 1)
        {
            ++fastStreak;
            slowStreak = 0;
        }
        else
        {
            slowStreak = 0;
            fastStreak = 0;
        }

        if (slowStreak >= 3 && activeBitrate > 200000)
        {
            activeBitrate = std::max(200000, activeBitrate * 3 / 4);
            slowStreak = 0;
            encoder.setBitrate(activeBitrate);
            Log::info("congestion (queue=" + std::to_string(aggStats.maxQueueDepth) +
                      "), bitrate " + std::to_string(activeBitrate));
        }
        else if (fastStreak >= 30 && activeBitrate < ceiling)
        {
            activeBitrate = std::min(ceiling, std::max(activeBitrate + 100000, activeBitrate * 5 / 4));
            fastStreak = 0;
            encoder.setBitrate(activeBitrate);
            Log::info("link recovered, bitrate " + std::to_string(activeBitrate));
        }

        const auto elapsed = std::chrono::steady_clock::now() - frameStart;
        if (elapsed < frameInterval)
        {
            std::this_thread::sleep_for(frameInterval - elapsed);
        }
    }

    tray.stop();
    if (clipboardThread.joinable())
    {
        clipboardThread.join();
    }
    SocketUtils::closeSocket(listenSock);
    injector.shutdown();
    SocketUtils::cleanup();
    return 0;
}
