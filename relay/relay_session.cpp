// 一个房间的配对。主机留控制连接，每个观看端再要一条数据连接。
// 中继只转发字节，不看密钥。每个观看端单独握手，所以不能把多路画面塞进同一条加密连接。
#include "relay_session.hpp"

#include "config.hpp"
#include "log.hpp"
#include "protocol.hpp"
#include "socket_utils.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <poll.h>
#include <sys/socket.h>
#endif

namespace
{

constexpr int kRoleHostControl = 1;
constexpr int kRoleViewer = 2;
constexpr int kRoleHostData = 3;
constexpr int kHostControlHeartbeatMs = 15000;

struct Hello
{
    int role = 0;
    std::string room;
    std::string candidate;
    uint32_t session = 0;
};

struct PendingSession
{
    SOCKET viewer = INVALID_SOCKET;
    SOCKET hostData = INVALID_SOCKET;
    std::atomic<bool> cancelled{false};
    std::mutex mu;
    std::condition_variable cv;
};

struct Room
{
    SOCKET hostControl = INVALID_SOCKET;
    std::string candidate;
    uint32_t nextId = 1;
    std::mutex sendMu;
    std::map<uint32_t, std::shared_ptr<PendingSession>> waiting;
};

std::mutex roomsMu;
std::map<std::string, std::shared_ptr<Room>> rooms;

std::shared_ptr<Room> getOrCreateRoomLocked(const std::string &name)
{
    auto it = rooms.find(name);
    if (it != rooms.end())
    {
        return it->second;
    }
    auto created = std::make_shared<Room>();
    rooms.emplace(name, created);
    return created;
}

void cleanupRoomIfIdleLocked(const std::string &name)
{
    auto it = rooms.find(name);
    if (it != rooms.end() && it->second->hostControl == INVALID_SOCKET && it->second->waiting.empty())
    {
        rooms.erase(it);
    }
}

int pollReadable(SOCKET sock, int timeoutMs)
{
#if defined(_WIN32)
    WSAPOLLFD pfd{};
    pfd.fd = sock;
    pfd.events = POLLRDNORM;
    return WSAPoll(&pfd, 1, timeoutMs);
#else
    pollfd pfd{};
    pfd.fd = sock;
    pfd.events = POLLIN;
    return poll(&pfd, 1, timeoutMs);
#endif
}

bool readHello(SOCKET sock, Hello &hello)
{
    Packet packet;
    if (!SocketUtils::recvPacket(sock, packet) || packet.header.cmd != CMD_RELAY_HELLO || packet.body.empty())
    {
        Log::warn("relay expected hello");
        return false;
    }
    hello.role = static_cast<unsigned char>(packet.body[0]);
    const auto nul = std::find(packet.body.begin() + 1, packet.body.end(), '\0');
    hello.room.assign(packet.body.begin() + 1, nul);
    if (nul != packet.body.end())
    {
        const std::string tail(nul + 1, packet.body.end());
        if (hello.role == kRoleHostData && tail.size() >= 4)
        {
            std::memcpy(&hello.session, tail.data(), 4);
        }
        else
        {
            hello.candidate = tail;
        }
    }
    return !hello.room.empty() &&
           (hello.role == kRoleHostControl || hello.role == kRoleViewer || hello.role == kRoleHostData);
}

void copyOneWay(SOCKET from, SOCKET to)
{
    char buffer[64 * 1024];
    while (true)
    {
        const int got = recv(from, buffer, static_cast<int>(sizeof(buffer)), 0);
        if (got <= 0)
        {
            break;
        }
        int sent = 0;
        while (sent < got)
        {
#if defined(_WIN32)
            const int flags = 0;
#else
            const int flags = MSG_NOSIGNAL;
#endif
            const int n = send(to, buffer + sent, got - sent, flags);
            if (n <= 0)
            {
#if defined(_WIN32)
                shutdown(from, SD_BOTH);
#else
                shutdown(from, SHUT_RDWR);
#endif
                return;
            }
            sent += n;
        }
    }
#if defined(_WIN32)
    shutdown(to, SD_BOTH);
#else
    shutdown(to, SHUT_RDWR);
#endif
}

void bridge(SOCKET host, SOCKET viewer, const std::string &room, uint32_t session)
{
    Log::info("relay bridging room " + room + " session " + std::to_string(session));
    std::thread one(copyOneWay, host, viewer);
    std::thread two(copyOneWay, viewer, host);
    one.join();
    two.join();
    SocketUtils::closeSocket(host);
    SocketUtils::closeSocket(viewer);
    Log::info("relay session closed " + std::to_string(session));
}

bool sendToHost(Room &room, SOCKET expectedSock, int cmd, const std::vector<char> &body)
{
    std::lock_guard<std::mutex> lock(room.sendMu);
    if (room.hostControl == INVALID_SOCKET || (expectedSock != INVALID_SOCKET && room.hostControl != expectedSock))
    {
        return false;
    }
    return SocketUtils::sendPacket(room.hostControl, cmd, body);
}

std::vector<char> makeAttachBody(uint32_t session, const std::string &candidate)
{
    std::vector<char> body(4 + candidate.size());
    std::memcpy(body.data(), &session, 4);
    if (!candidate.empty())
    {
        std::memcpy(body.data() + 4, candidate.data(), candidate.size());
    }
    return body;
}

void hostControl(SOCKET sock, const Hello &hello)
{
    std::shared_ptr<Room> room;
    std::vector<std::vector<char>> pendingAttaches;

    {
        std::lock_guard<std::mutex> lock(roomsMu);
        room = getOrCreateRoomLocked(hello.room);
        if (room->hostControl != INVALID_SOCKET)
        {
            Log::warn("relay room already has a host: " + hello.room);
            SocketUtils::closeSocket(sock);
            return;
        }
        room->hostControl = sock;
        room->candidate = hello.candidate;
        pendingAttaches.reserve(room->waiting.size());
        for (const auto &item : room->waiting)
        {
            pendingAttaches.push_back(makeAttachBody(item.first, room->candidate));
        }
    }

    // 解锁全局 roomsMu 后再发包，避免单个慢主机阻塞所有房间
    for (const auto &attach : pendingAttaches)
    {
        if (!sendToHost(*room, sock, CMD_RELAY_ATTACH, attach))
        {
            break;
        }
    }

    Log::info("host control connected for room " + hello.room);
    SocketUtils::setRecvTimeout(sock, kHostControlHeartbeatMs);
    SocketUtils::setSendTimeout(sock, 5000);

    while (true)
    {
        Packet packet;
        const IoStatus st = SocketUtils::recvPacketStatus(sock, packet, nullptr, false);
        if (st == IoStatus::Ok)
        {
            continue;
        }
        if (st == IoStatus::Timeout)
        {
            // 定期探测主机控制连接是否仍存活，避免半开连接永久霸占房间
            if (!sendToHost(*room, sock, CMD_HEARTBEAT, {}))
            {
                Log::warn("host control heartbeat failed for room " + hello.room);
                break;
            }
            continue;
        }
        break;
    }

    {
        std::lock_guard<std::mutex> lock(roomsMu);
        {
            std::lock_guard<std::mutex> sendLock(room->sendMu);
            if (room->hostControl == sock)
            {
                room->hostControl = INVALID_SOCKET;
            }
        }
        cleanupRoomIfIdleLocked(hello.room);
    }
    SocketUtils::closeSocket(sock);
    Log::info("host control closed for room " + hello.room);
}

void viewerSession(SOCKET sock, const Hello &hello)
{
    auto pending = std::make_shared<PendingSession>();
    pending->viewer = sock;

    std::shared_ptr<Room> room;
    uint32_t session = 0;
    std::string candidate;
    bool notifyHost = false;

    {
        std::lock_guard<std::mutex> lock(roomsMu);
        room = getOrCreateRoomLocked(hello.room);
        session = room->nextId++;
        room->waiting[session] = pending;
        candidate = room->candidate;
        notifyHost = (room->hostControl != INVALID_SOCKET);
    }

    auto eraseWaiting = [&]() {
        std::lock_guard<std::mutex> lock(roomsMu);
        room->waiting.erase(session);
        cleanupRoomIfIdleLocked(hello.room);
    };

    if (notifyHost)
    {
        if (!sendToHost(*room, INVALID_SOCKET, CMD_RELAY_ATTACH, makeAttachBody(session, candidate)))
        {
            Log::warn("failed to notify host about a viewer");
        }
    }

    const std::vector<char> notice = makeAttachBody(session, candidate);
    if (!SocketUtils::sendPacket(sock, CMD_RELAY_CANDIDATE, notice))
    {
        pending->cancelled = true;
        eraseWaiting();
        SocketUtils::closeSocket(sock);
        return;
    }

    bool proceed = false;
    const auto decisionDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!pending->cancelled && !proceed && std::chrono::steady_clock::now() < decisionDeadline)
    {
        const int ready = pollReadable(sock, 200);
        if (ready < 0)
        {
            pending->cancelled = true;
            break;
        }
        if (ready > 0)
        {
            Packet packet;
            if (!SocketUtils::recvPacket(sock, packet))
            {
                pending->cancelled = true;
                break;
            }
            if (packet.header.cmd == CMD_RELAY_CANCEL)
            {
                pending->cancelled = true;
                break;
            }
            if (packet.header.cmd == CMD_RELAY_PROCEED)
            {
                proceed = true;
            }
        }
    }
    if (!proceed)
    {
        pending->cancelled = true;
    }

    SOCKET hostDataSock = INVALID_SOCKET;
    const auto dataDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (proceed && !pending->cancelled && hostDataSock == INVALID_SOCKET &&
           std::chrono::steady_clock::now() < dataDeadline)
    {
        std::unique_lock<std::mutex> lock(pending->mu);
        pending->cv.wait_for(lock, std::chrono::milliseconds(200));
        hostDataSock = pending->hostData;
    }

    eraseWaiting();

    if (pending->cancelled || hostDataSock == INVALID_SOCKET)
    {
        SocketUtils::closeSocket(sock);
        SOCKET leftover = INVALID_SOCKET;
        {
            std::lock_guard<std::mutex> lock(pending->mu);
            pending->cancelled = true;
            leftover = pending->hostData;
            pending->hostData = INVALID_SOCKET;
        }
        if (leftover != INVALID_SOCKET)
        {
            SocketUtils::closeSocket(leftover);
        }
        Log::info("relay viewer left before bridge, session " + std::to_string(session));
        return;
    }

    bridge(hostDataSock, sock, hello.room, session);
}

void hostData(SOCKET sock, const Hello &hello)
{
    std::shared_ptr<PendingSession> pending;
    {
        std::lock_guard<std::mutex> lock(roomsMu);
        auto roomIt = rooms.find(hello.room);
        if (roomIt == rooms.end())
        {
            SocketUtils::closeSocket(sock);
            return;
        }
        auto found = roomIt->second->waiting.find(hello.session);
        if (found == roomIt->second->waiting.end() || found->second->cancelled)
        {
            SocketUtils::closeSocket(sock);
            return;
        }
        pending = found->second;
    }
    {
        std::lock_guard<std::mutex> lock(pending->mu);
        if (pending->cancelled || pending->hostData != INVALID_SOCKET)
        {
            // 已取消或重复 session 时关闭多余连接，防止 fd 泄漏
            SocketUtils::closeSocket(sock);
            return;
        }
        pending->hostData = sock;
    }
    pending->cv.notify_all();
}

} // namespace

void handleRelayClient(SOCKET sock)
{
    SocketUtils::setRecvTimeout(sock, 15000);
    Hello hello;
    if (!readHello(sock, hello))
    {
        SocketUtils::closeSocket(sock);
        return;
    }
    if (hello.role == kRoleHostControl)
    {
        hostControl(sock, hello);
    }
    else if (hello.role == kRoleViewer)
    {
        viewerSession(sock, hello);
    }
    else
    {
        hostData(sock, hello);
    }
}
