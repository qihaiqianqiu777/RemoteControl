#include "viewer_hub.hpp"

#include "auth_session.hpp"
#include "log.hpp"
#include "socket_utils.hpp"
#include "stream_crypto.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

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
        int32_t modifiers = 0;
        if (readI32(packet.body, 0, key) && readI32(packet.body, 1, down))
        {
            // 第三个 int32 是 Qt 修饰位。没有它的旧客户端就当 0，主键盘行为不变。
            readI32(packet.body, 2, modifiers);
            Log::debug(std::string("key ") + (down ? "down " : "up ") + std::to_string(key));
            injector.key(key, down != 0, modifiers);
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


bool hasViewers()
{
    std::lock_guard<std::mutex> lock(viewersMu);
    return !viewers.empty();
}

