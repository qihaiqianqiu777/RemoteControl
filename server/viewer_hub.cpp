#include "viewer_hub.hpp"

#include "auth_session.hpp"
#include "log.hpp"
#include "socket_utils.hpp"
#include "stream_crypto.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

namespace
{
constexpr std::size_t kHighWaterPackets = 6;
constexpr std::size_t kMaxQueuedPackets = 20;
constexpr std::size_t kMaxQueuedBytes = 2 * 1024 * 1024;
constexpr int kMaxConsecutiveDrops = 5;
constexpr int64_t kIdrCooldownMs = 500;

std::atomic<int64_t> lastIdrRequestMs{0};

void shutdownViewerSocket(SOCKET sock)
{
    if (sock == INVALID_SOCKET)
    {
        return;
    }
#ifdef _WIN32
    ::shutdown(sock, SD_BOTH);
#else
    ::shutdown(sock, SHUT_RDWR);
#endif
}

void requestKeyframeThrottled()
{
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    int64_t prev = lastIdrRequestMs.load(std::memory_order_relaxed);
    if (nowMs - prev < kIdrCooldownMs)
    {
        return;
    }
    if (lastIdrRequestMs.compare_exchange_strong(prev, nowMs))
    {
        needKeyframe.store(true);
    }
}

void dropQueuedVideoLocked(Viewer &viewer)
{
    std::deque<OutboundPacket> kept;
    std::size_t bytes = 0;
    for (auto &pkt : viewer.sendQueue)
    {
        if (!pkt.isVideo)
        {
            bytes += pkt.body ? pkt.body->size() : 0;
            kept.push_back(std::move(pkt));
        }
    }
    viewer.sendQueue.swap(kept);
    viewer.queuedBytes = bytes;
    viewer.awaitingKeyframe = true;
}

void releaseViewerInputs(Viewer &viewer)
{
    std::vector<int32_t> keys;
    std::vector<int32_t> buttons;
    {
        std::lock_guard<std::mutex> lock(viewer.inputMu);
        keys.assign(viewer.pressedKeys.begin(), viewer.pressedKeys.end());
        buttons.assign(viewer.pressedButtons.begin(), viewer.pressedButtons.end());
        viewer.pressedKeys.clear();
        viewer.pressedButtons.clear();
    }
    for (int32_t key : keys)
    {
        injector.key(key, false, 0);
    }
    for (int32_t button : buttons)
    {
        injector.button(button, false);
    }
}

void sendLoop(const std::shared_ptr<Viewer> &viewer)
{
    while (true)
    {
        OutboundPacket pkt;
        {
            std::unique_lock<std::mutex> lock(viewer->queueMu);
            viewer->queueCv.wait(lock, [&]() {
                return !viewer->alive.load() || !viewer->sendQueue.empty();
            });
            if (!viewer->alive.load())
            {
                break;
            }
            pkt = std::move(viewer->sendQueue.front());
            viewer->sendQueue.pop_front();
            if (pkt.body)
            {
                viewer->queuedBytes -= pkt.body->size();
            }
        }

        static const std::vector<char> kEmptyBody;
        const std::vector<char> &payload = pkt.body ? *pkt.body : kEmptyBody;
        if (!SocketUtils::sendPacket(viewer->sock, pkt.cmd, payload, &viewer->crypto))
        {
            viewer->alive.store(false);
            shutdownViewerSocket(viewer->sock);
            break;
        }
    }
}

struct EnqueueOutcome
{
    bool congested = false;
    bool dropped = false;
    std::size_t queueDepth = 0;
};

EnqueueOutcome enqueuePacket(
    const std::shared_ptr<Viewer> &viewer,
    int cmd,
    const std::shared_ptr<const std::vector<char>> &body,
    bool isVideo,
    bool isKeyframe)
{
    EnqueueOutcome out;
    bool kickSlowViewer = false;

    {
        std::lock_guard<std::mutex> lock(viewer->queueMu);
        if (!viewer->alive.load())
        {
            return out;
        }

        if (cmd == CMD_HEARTBEAT && !viewer->sendQueue.empty())
        {
            out.queueDepth = viewer->sendQueue.size();
            return out;
        }

        if (isVideo)
        {
            if (viewer->awaitingKeyframe)
            {
                if (!isKeyframe)
                {
                    out.queueDepth = viewer->sendQueue.size();
                    return out;
                }
                viewer->awaitingKeyframe = false;
            }

            const std::size_t pktSize = body ? body->size() : 0;
            const bool overflow =
                viewer->sendQueue.size() >= kMaxQueuedPackets ||
                viewer->queuedBytes + pktSize > kMaxQueuedBytes;

            if (overflow)
            {
                dropQueuedVideoLocked(*viewer);
                out.dropped = true;
                out.congested = true;
                ++viewer->consecutiveDrops;

                if (viewer->consecutiveDrops >= kMaxConsecutiveDrops)
                {
                    viewer->alive.store(false);
                    kickSlowViewer = true;
                }
                else if (isKeyframe && pktSize <= kMaxQueuedBytes)
                {
                    viewer->awaitingKeyframe = false;
                    viewer->sendQueue.push_back(OutboundPacket{cmd, body, true, true});
                    viewer->queuedBytes += pktSize;
                }
                else
                {
                    requestKeyframeThrottled();
                }

                out.queueDepth = viewer->sendQueue.size();
                viewer->queueCv.notify_one();
            }
            else
            {
                if (isKeyframe && viewer->sendQueue.size() < kHighWaterPackets)
                {
                    viewer->consecutiveDrops = 0;
                }
                viewer->sendQueue.push_back(OutboundPacket{cmd, body, true, isKeyframe});
                viewer->queuedBytes += pktSize;
                out.queueDepth = viewer->sendQueue.size();
                out.congested = (out.queueDepth >= kHighWaterPackets);
                viewer->queueCv.notify_one();
            }
        }
        else
        {
            viewer->sendQueue.push_back(OutboundPacket{cmd, body, false, false});
            viewer->queuedBytes += body ? body->size() : 0;
            out.queueDepth = viewer->sendQueue.size();
            viewer->queueCv.notify_one();
        }
    }

    if (kickSlowViewer)
    {
        Log::warn("disconnecting slow viewer due to repeated queue overflow");
        shutdownViewerSocket(viewer->sock);
    }

    return out;
}
} // namespace

std::mutex viewersMu;
std::vector<std::shared_ptr<Viewer>> viewers;
std::atomic<int> requestedBitrate{0};
std::atomic<bool> needKeyframe{false};
InputInjector injector;
ServerClipboard serverClipboard;
ServerFileReceiver fileReceiver;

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

void sendToSingleViewer(const std::shared_ptr<Viewer> &viewer, int cmd, const std::vector<char> &body)
{
    if (!viewer || !viewer->alive.load())
    {
        return;
    }
    auto sharedBody = std::make_shared<const std::vector<char>>(body);
    enqueuePacket(viewer, cmd, sharedBody, false, false);
}

void handleViewerPacket(const std::shared_ptr<Viewer> &viewer, const Packet &packet)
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
            {
                std::lock_guard<std::mutex> lock(viewer->inputMu);
                if (down != 0)
                {
                    viewer->pressedButtons.insert(button);
                }
                else
                {
                    viewer->pressedButtons.erase(button);
                }
            }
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
            readI32(packet.body, 2, modifiers);
            {
                std::lock_guard<std::mutex> lock(viewer->inputMu);
                if (down != 0)
                {
                    viewer->pressedKeys.insert(key);
                }
                else
                {
                    viewer->pressedKeys.erase(key);
                }
            }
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
        return;
    }
    if (packet.header.cmd == CMD_CLIPBOARD_TEXT)
    {
        if (!packet.body.empty() && packet.body.size() <= Protocol::kMaxClipboardBytes)
        {
            serverClipboard.applyRemoteText(std::string(packet.body.begin(), packet.body.end()));
        }
        return;
    }
    if (packet.header.cmd == CMD_FILE_BEGIN)
    {
        uint32_t transferId = 0;
        uint64_t totalSize = 0;
        std::string fileName;
        if (!Protocol::parseFileBeginBody(packet.body, transferId, totalSize, fileName))
        {
            return;
        }
        std::string err;
        if (!fileReceiver.handleBegin(viewer.get(), transferId, totalSize, fileName, err))
        {
            sendToSingleViewer(viewer, CMD_FILE_ACK, Protocol::makeFileAckBody(transferId, 1, err));
        }
        return;
    }
    if (packet.header.cmd == CMD_FILE_CHUNK)
    {
        uint32_t transferId = 0;
        const char *data = nullptr;
        std::size_t len = 0;
        if (!Protocol::parseFileChunkBody(packet.body, transferId, data, len))
        {
            return;
        }
        std::string err;
        if (!fileReceiver.handleChunk(viewer.get(), transferId, data, len, err))
        {
            sendToSingleViewer(viewer, CMD_FILE_ACK, Protocol::makeFileAckBody(transferId, 1, err));
        }
        return;
    }
    if (packet.header.cmd == CMD_FILE_END)
    {
        uint32_t transferId = 0;
        if (!Protocol::parseFileEndBody(packet.body, transferId))
        {
            return;
        }
        std::string savedOrErr;
        const bool ok = fileReceiver.handleEnd(viewer.get(), transferId, savedOrErr);
        sendToSingleViewer(viewer, CMD_FILE_ACK, Protocol::makeFileAckBody(transferId, ok ? 0 : 1, savedOrErr));
        return;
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
        const IoStatus status = SocketUtils::recvPacketStatus(viewer->sock, packet, &viewer->crypto, false);
        if (status == IoStatus::Timeout)
        {
            continue;
        }
        if (status != IoStatus::Ok)
        {
            break;
        }
        handleViewerPacket(viewer, packet);
    }

    viewer->alive.store(false);
    shutdownViewerSocket(viewer->sock);
    viewer->queueCv.notify_all();
    removeViewer(viewer);
    releaseViewerInputs(*viewer);
    fileReceiver.cancelAllForOwner(viewer.get());

    if (viewer->sendThread.joinable())
    {
        viewer->sendThread.join();
    }

    SocketUtils::closeSocket(viewer->sock);
    viewer->sock = INVALID_SOCKET;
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

    if (!SocketUtils::sendPacket(
            viewer->sock,
            CMD_STREAM_INFO,
            streamInfoBody(captureWidth, captureHeight, frameWidth, frameHeight),
            &viewer->crypto))
    {
        SocketUtils::closeSocket(viewer->sock);
        viewer->sock = INVALID_SOCKET;
        return false;
    }

    viewer->awaitingKeyframe = true;
    viewer->sendThread = std::thread(sendLoop, viewer);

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
    if (snapshot.empty())
    {
        return;
    }

    auto sharedBody = std::make_shared<const std::vector<char>>(body);
    for (const auto &viewer : snapshot)
    {
        if (!viewer->alive.load())
        {
            continue;
        }
        enqueuePacket(viewer, cmd, sharedBody, false, false);
    }
}

BroadcastStats broadcastVideo(const std::vector<char> &body, bool keyframe)
{
    BroadcastStats stats;
    std::vector<std::shared_ptr<Viewer>> snapshot;
    {
        std::lock_guard<std::mutex> lock(viewersMu);
        snapshot = viewers;
    }
    if (snapshot.empty())
    {
        return stats;
    }

    auto sharedBody = std::make_shared<const std::vector<char>>(body);
    for (const auto &viewer : snapshot)
    {
        if (!viewer->alive.load())
        {
            continue;
        }
        ++stats.activeViewers;
        const EnqueueOutcome res = enqueuePacket(viewer, CMD_VIDEO_PACKET, sharedBody, true, keyframe);
        if (res.congested)
        {
            ++stats.congestedViewers;
        }
        if (res.dropped)
        {
            ++stats.droppedViewers;
        }
        if (res.queueDepth > stats.maxQueueDepth)
        {
            stats.maxQueueDepth = res.queueDepth;
        }
    }
    return stats;
}

bool hasViewers()
{
    std::lock_guard<std::mutex> lock(viewersMu);
    return !viewers.empty();
}

int viewerCount()
{
    std::lock_guard<std::mutex> lock(viewersMu);
    return static_cast<int>(viewers.size());
}
