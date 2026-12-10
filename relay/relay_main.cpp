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
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace
{

constexpr int kRoleHostControl = 1;
constexpr int kRoleViewer = 2;
constexpr int kRoleHostData = 3;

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
std::map<std::string, Room> rooms;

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

void splice(SOCKET from, SOCKET to)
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
    std::thread one(splice, host, viewer);
    std::thread two(splice, viewer, host);
    one.join();
    two.join();
    SocketUtils::closeSocket(host);
    SocketUtils::closeSocket(viewer);
    Log::info("relay session closed " + std::to_string(session));
}

bool sendToHost(Room &room, int cmd, const std::vector<char> &body)
{
    std::lock_guard<std::mutex> lock(room.sendMu);
    if (room.hostControl == INVALID_SOCKET)
    {
        return false;
    }
    return SocketUtils::sendPacket(room.hostControl, cmd, body);
}

void hostControl(SOCKET sock, const Hello &hello)
{
    {
        std::lock_guard<std::mutex> lock(roomsMu);
        Room &room = rooms[hello.room];
        if (room.hostControl != INVALID_SOCKET)
        {
            Log::warn("relay room already has a host: " + hello.room);
            SocketUtils::closeSocket(sock);
            return;
        }
        room.hostControl = sock;
        room.candidate = hello.candidate;
        for (const auto &item : room.waiting)
        {
            std::vector<char> body(4 + room.candidate.size());
            std::memcpy(body.data(), &item.first, 4);
            if (!room.candidate.empty())
            {
                std::memcpy(body.data() + 4, room.candidate.data(), room.candidate.size());
            }
            sendToHost(room, CMD_RELAY_ATTACH, body);
        }
    }
    Log::info("host control connected for room " + hello.room);
    SocketUtils::setRecvTimeout(sock, 0);
    while (true)
    {
        Packet packet;
        if (!SocketUtils::recvPacket(sock, packet))
        {
            break;
        }
    }
    std::lock_guard<std::mutex> lock(roomsMu);
    Room &room = rooms[hello.room];
    if (room.hostControl == sock)
    {
        room.hostControl = INVALID_SOCKET;
    }
    SocketUtils::closeSocket(sock);
    Log::info("host control closed for room " + hello.room);
}

void viewerSession(SOCKET sock, const Hello &hello)
{
    std::shared_ptr<PendingSession> pending = std::make_shared<PendingSession>();
    pending->viewer = sock;
    uint32_t session = 0;
    std::string candidate;
    {
        std::lock_guard<std::mutex> lock(roomsMu);
        Room &room = rooms[hello.room];
        session = room.nextId++;
        room.waiting[session] = pending;
        candidate = room.candidate;
        std::vector<char> attach(4 + candidate.size());
        std::memcpy(attach.data(), &session, 4);
        if (!candidate.empty())
        {
            std::memcpy(attach.data() + 4, candidate.data(), candidate.size());
        }
        if (room.hostControl != INVALID_SOCKET && !sendToHost(room, CMD_RELAY_ATTACH, attach))
        {
            Log::warn("failed to notify host about a viewer");
        }
    }

    std::vector<char> notice(4 + candidate.size());
    std::memcpy(notice.data(), &session, 4);
    if (!candidate.empty())
    {
        std::memcpy(notice.data() + 4, candidate.data(), candidate.size());
    }
    if (!SocketUtils::sendPacket(sock, CMD_RELAY_CANDIDATE, notice))
    {
        SocketUtils::closeSocket(sock);
        return;
    }

    bool proceed = false;
    const auto decisionDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!pending->cancelled && !proceed && std::chrono::steady_clock::now() < decisionDeadline)
    {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(sock, &fds);
        timeval tv{};
        tv.tv_sec = 0;
        tv.tv_usec = 200000;
#if defined(_WIN32)
        const int ready = select(0, &fds, nullptr, nullptr, &tv);
#else
        const int ready = select(static_cast<int>(sock) + 1, &fds, nullptr, nullptr, &tv);
#endif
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

    SOCKET hostData = INVALID_SOCKET;
    const auto dataDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (proceed && !pending->cancelled && hostData == INVALID_SOCKET &&
           std::chrono::steady_clock::now() < dataDeadline)
    {
        std::unique_lock<std::mutex> lock(pending->mu);
        pending->cv.wait_for(lock, std::chrono::milliseconds(200));
        hostData = pending->hostData;
    }

    {
        std::lock_guard<std::mutex> lock(roomsMu);
        rooms[hello.room].waiting.erase(session);
    }
    if (pending->cancelled || hostData == INVALID_SOCKET)
    {
        SocketUtils::closeSocket(sock);
        if (hostData != INVALID_SOCKET)
        {
            SocketUtils::closeSocket(hostData);
        }
        Log::info("relay viewer left before bridge, session " + std::to_string(session));
        return;
    }
    bridge(hostData, sock, hello.room, session);
}

void hostData(SOCKET sock, const Hello &hello)
{
    std::shared_ptr<PendingSession> pending;
    {
        std::lock_guard<std::mutex> lock(roomsMu);
        auto room = rooms.find(hello.room);
        if (room == rooms.end())
        {
            SocketUtils::closeSocket(sock);
            return;
        }
        auto found = room->second.waiting.find(hello.session);
        if (found == room->second.waiting.end() || found->second->cancelled)
        {
            SocketUtils::closeSocket(sock);
            return;
        }
        pending = found->second;
    }
    {
        std::lock_guard<std::mutex> lock(pending->mu);
        if (pending->cancelled)
        {
            SocketUtils::closeSocket(sock);
            return;
        }
        pending->hostData = sock;
    }
    pending->cv.notify_all();
}

} // namespace

int main(int argc, char **argv)
{
    AppConfig config = AppConfig::load(argc, argv);
    if (config.showHelp)
    {
        std::cout << "RemoteRelay [--port N] [--log-level info] [--log-file path]\n"
                     "一个房间一个主机，可以同时接多个观看端。\n"
                     "主机先留一条控制连接。每来一个观看端，主机再连一条数据连接，中继只做字节转发。\n"
                     "中继不会打洞。两边都要能连到这台机器。\n";
        return 0;
    }
    Log::configure(config.logLevel, config.logFile);
    if (!config.error.empty())
    {
        Log::error(config.error);
        return 1;
    }
    if (!SocketUtils::init())
    {
        return 1;
    }

    const SOCKET listenSock = SocketUtils::createTcpSocket();
    if (listenSock == INVALID_SOCKET || !SocketUtils::bindAndListen(listenSock, config.port))
    {
        SocketUtils::closeSocket(listenSock);
        SocketUtils::cleanup();
        return 1;
    }
    Log::info("relay listening on 0.0.0.0:" + std::to_string(config.port));

    while (true)
    {
        const SOCKET sock = SocketUtils::acceptClient(listenSock);
        if (sock == INVALID_SOCKET)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        std::thread([sock]()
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
                    })
            .detach();
    }
}
