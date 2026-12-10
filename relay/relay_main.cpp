#include "config.hpp"
#include "log.hpp"
#include "protocol.hpp"
#include "socket_utils.hpp"

#include <chrono>
#include <cstring>
#include <iostream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace
{

constexpr int kRoleHost = 1;
constexpr int kRoleViewer = 2;

struct Pending
{
    SOCKET host = INVALID_SOCKET;
    SOCKET viewer = INVALID_SOCKET;
};

std::mutex roomsMu;
std::map<std::string, Pending> rooms;

bool readHello(SOCKET sock, int &role, std::string &room)
{
    Packet packet;
    if (!SocketUtils::recvPacket(sock, packet))
    {
        return false;
    }
    if (packet.header.cmd != CMD_RELAY_HELLO || packet.body.empty())
    {
        Log::warn("relay expected hello");
        return false;
    }
    role = static_cast<unsigned char>(packet.body[0]);
    room.assign(packet.body.begin() + 1, packet.body.end());
    return (role == kRoleHost || role == kRoleViewer) && !room.empty();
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
                shutdown(from, 
#if defined(_WIN32)
                         SD_BOTH
#else
                         SHUT_RDWR
#endif
                );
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

void bridge(SOCKET host, SOCKET viewer, const std::string &room)
{
    Log::info("relay bridging room " + room);
    std::thread one(splice, host, viewer);
    std::thread two(splice, viewer, host);
    one.join();
    two.join();
    SocketUtils::closeSocket(host);
    SocketUtils::closeSocket(viewer);
    Log::info("relay room closed " + room);
}

void onHello(SOCKET sock, int role, const std::string &room)
{
    SOCKET host = INVALID_SOCKET;
    SOCKET viewer = INVALID_SOCKET;
    {
        std::lock_guard<std::mutex> lock(roomsMu);
        Pending &pending = rooms[room];
        SOCKET &slot = role == kRoleHost ? pending.host : pending.viewer;
        if (slot != INVALID_SOCKET)
        {
            Log::warn("relay room already has that role: " + room);
            SocketUtils::closeSocket(sock);
            return;
        }
        slot = sock;
        if (pending.host != INVALID_SOCKET && pending.viewer != INVALID_SOCKET)
        {
            host = pending.host;
            viewer = pending.viewer;
            rooms.erase(room);
        }
    }
    if (host != INVALID_SOCKET && viewer != INVALID_SOCKET)
    {
        bridge(host, viewer, room);
    }
}

} // namespace

int main(int argc, char **argv)
{
    AppConfig config = AppConfig::load(argc, argv);
    if (config.showHelp)
    {
        std::cout << "RemoteRelay [--port N] [--log-level info] [--log-file path]\n"
                     "Hosts and viewers connect outward to this process.\n"
                     "It pairs one host and one viewer per room, then copies bytes.\n"
                     "It does not punch NAT by itself. Run it on a machine both sides can reach.\n";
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
                        int role = 0;
                        std::string room;
                        if (!readHello(sock, role, room))
                        {
                            SocketUtils::closeSocket(sock);
                            return;
                        }
                        SocketUtils::setRecvTimeout(sock, 120000);
                        Log::info(std::string(role == kRoleHost ? "host" : "viewer") + " waiting in room " + room);
                        onHello(sock, role, room);
                    })
            .detach();
    }
}
