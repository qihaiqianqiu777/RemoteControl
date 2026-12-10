#include "auth_session.hpp"
#include "bgra_scale.hpp"
#include "config.hpp"
#include "h264_encoder.hpp"
#include "input_inject.hpp"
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

namespace
{

struct Viewer
{
    SOCKET sock = INVALID_SOCKET;
    std::mutex sendMu;
    StreamCipher crypto;
    std::atomic<bool> alive{true};
};

std::mutex viewersMu;
std::vector<std::shared_ptr<Viewer>> viewers;
std::atomic<int> requestedBitrate{0};
std::atomic<bool> needKeyframe{false};
InputInjector injector;

bool sendRelayHello(SOCKET sock, int role, const std::string &room, const std::string &extra, uint32_t session, bool withSession)
{
    std::vector<char> body;
    body.push_back(static_cast<char>(role));
    body.insert(body.end(), room.begin(), room.end());
    if (!extra.empty() || withSession)
    {
        body.push_back('\0');
    }
    if (withSession)
    {
        const char *bytes = reinterpret_cast<const char *>(&session);
        body.insert(body.end(), bytes, bytes + 4);
    }
    else if (!extra.empty())
    {
        body.insert(body.end(), extra.begin(), extra.end());
    }
    return SocketUtils::sendPacket(sock, CMD_RELAY_HELLO, body);
}

bool sendToViewer(const std::shared_ptr<Viewer> &viewer, int cmd, const std::vector<char> &body)
{
    std::lock_guard<std::mutex> lock(viewer->sendMu);
    if (!viewer->alive.load())
    {
        return false;
    }
    if (!SocketUtils::sendPacket(viewer->sock, cmd, body, &viewer->crypto))
    {
        viewer->alive.store(false);
        return false;
    }
    return true;
}

std::vector<char> streamInfoBody(int captureWidth, int captureHeight, int frameWidth, int frameHeight)
{
    const int32_t values[4] = {captureWidth, captureHeight, frameWidth, frameHeight};
    return std::vector<char>(
        reinterpret_cast<const char *>(values),
        reinterpret_cast<const char *>(values) + sizeof(values));
}

bool readI32(const std::vector<char> &body, int index, int32_t &out)
{
    const std::size_t offset = static_cast<std::size_t>(index) * 4;
    if (body.size() < offset + 4)
    {
        return false;
    }
    std::memcpy(&out, body.data() + offset, 4);
    return true;
}

void handleViewerPacket(const Packet &packet)
{
    if (packet.header.cmd == CMD_MOUSE_MOVE)
    {
        int32_t x = 0;
        int32_t y = 0;
        if (readI32(packet.body, 0, x) && readI32(packet.body, 1, y))
        {
            Log::debug("mouse move " + std::to_string(x) + "," + std::to_string(y));
            injector.moveTo(x, y);
        }
        return;
    }
    if (packet.header.cmd == CMD_MOUSE_BUTTON)
    {
        int32_t button = 0;
        int32_t down = 0;
        if (readI32(packet.body, 0, button) && readI32(packet.body, 1, down))
        {
            injector.button(button, down != 0);
        }
        return;
    }
    if (packet.header.cmd == CMD_MOUSE_WHEEL)
    {
        int32_t delta = 0;
        if (readI32(packet.body, 0, delta))
        {
            injector.wheel(delta);
        }
        return;
    }
    if (packet.header.cmd == CMD_KEY)
    {
        int32_t key = 0;
        int32_t down = 0;
        if (readI32(packet.body, 0, key) && readI32(packet.body, 1, down))
        {
            Log::debug(std::string("key ") + (down ? "down " : "up ") + std::to_string(key));
            injector.key(key, down != 0);
        }
        return;
    }
    if (packet.header.cmd == CMD_SET_BITRATE)
    {
        int32_t bitrate = 0;
        if (readI32(packet.body, 0, bitrate) && bitrate >= 100000 && bitrate <= 50000000)
        {
            requestedBitrate.store(bitrate);
            Log::info("viewer requested bitrate " + std::to_string(bitrate));
        }
    }
}

void removeViewer(const std::shared_ptr<Viewer> &viewer)
{
    std::lock_guard<std::mutex> lock(viewersMu);
    viewers.erase(
        std::remove(viewers.begin(), viewers.end(), viewer),
        viewers.end());
}

void receiveLoop(const std::shared_ptr<Viewer> &viewer)
{
    while (viewer->alive.load())
    {
        Packet packet;
        // 观看端不操作时不会有键鼠包。超时只说明这段时间是空闲，连接还在。
        const IoStatus status = SocketUtils::recvPacketStatus(viewer->sock, packet, &viewer->crypto, false);
        if (status == IoStatus::Timeout)
        {
            continue;
        }
        if (status != IoStatus::Ok)
        {
            break;
        }
        handleViewerPacket(packet);
    }

    viewer->alive.store(false);
    removeViewer(viewer);
    {
        std::lock_guard<std::mutex> lock(viewer->sendMu);
        SocketUtils::closeSocket(viewer->sock);
        viewer->sock = INVALID_SOCKET;
    }
    Log::info("viewer session ended");
}

bool publishViewer(const std::shared_ptr<Viewer> &viewer, const AppConfig &config, int captureWidth, int captureHeight, int frameWidth, int frameHeight)
{
    SocketUtils::setRecvTimeout(viewer->sock, config.recvTimeoutMs);
    SocketUtils::setSendTimeout(viewer->sock, config.recvTimeoutMs);
    if (!AuthSession::authenticateServer(viewer->sock, config.secret, viewer->crypto))
    {
        SocketUtils::closeSocket(viewer->sock);
        viewer->sock = INVALID_SOCKET;
        return false;
    }

    if (!sendToViewer(viewer, CMD_STREAM_INFO, streamInfoBody(captureWidth, captureHeight, frameWidth, frameHeight)))
    {
        SocketUtils::closeSocket(viewer->sock);
        viewer->sock = INVALID_SOCKET;
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(viewersMu);
        viewers.push_back(viewer);
    }
    needKeyframe.store(true);
    Log::info("viewer authenticated");
    return true;
}

void outputSize(int srcWidth, int srcHeight, int maxWidth, int &dstWidth, int &dstHeight)
{
    dstWidth = srcWidth & ~1;
    dstHeight = srcHeight & ~1;
    if (maxWidth > 0 && srcWidth > maxWidth)
    {
        dstWidth = std::max(2, maxWidth & ~1);
        dstHeight = std::max(2, (srcHeight * dstWidth / srcWidth) & ~1);
    }
    if (dstWidth < 2)
    {
        dstWidth = 2;
    }
    if (dstHeight < 2)
    {
        dstHeight = 2;
    }
}

void broadcast(int cmd, const std::vector<char> &body)
{
    std::vector<std::shared_ptr<Viewer>> snapshot;
    {
        std::lock_guard<std::mutex> lock(viewersMu);
        snapshot = viewers;
    }
    for (const auto &viewer : snapshot)
    {
        if (!viewer->alive.load())
        {
            continue;
        }
        sendToViewer(viewer, cmd, body);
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
        std::vector<std::shared_ptr<Viewer>> snapshot;
        {
            std::lock_guard<std::mutex> lock(viewersMu);
            snapshot = viewers;
        }
        if (snapshot.empty())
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
