#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

using SOCKET = int;
#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif
#ifndef SOCKET_ERROR
#define SOCKET_ERROR (-1)
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif
#endif

#include "log.hpp"
#include "protocol.hpp"
#include "read_exact.hpp"
#include "stream_crypto.hpp"

#include <string>

class SocketUtils
{
public:
    // 初始化套接字库。
    // Windows 必须先 WSAStartup。Linux 这里只挡住写已关闭套接字时的 SIGPIPE。
    static bool init()
    {
#if defined(_WIN32)
        WSADATA wsaData;
        if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0)
        {
            Log::error("WSAStartup failed: " + socketErrorText());
            return false;
        }
#else
        std::signal(SIGPIPE, SIG_IGN);
#endif
        return true;
    }

    // 程序结束前调用。Linux 没有对应的全局清理。
    static void cleanup()
    {
#if defined(_WIN32)
        WSACleanup();
#endif
    }

    // 创建 TCP socket
    static SOCKET createTcpSocket()
    {
        const SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (sock == INVALID_SOCKET)
        {
            Log::error("socket failed: " + socketErrorText());
            return sock;
        }

        setNoDelay(sock);
        return sock;
    }

    // 关闭 socket
    static void closeSocket(SOCKET sock)
    {
        if (sock != INVALID_SOCKET)
        {
#if defined(_WIN32)
            closesocket(sock);
#else
            ::close(sock);
#endif
        }
    }

    static bool setRecvTimeout(SOCKET sock, int timeoutMs)
    {
        return setTimeout(sock, SO_RCVTIMEO, timeoutMs, "SO_RCVTIMEO");
    }

    static bool setSendTimeout(SOCKET sock, int timeoutMs)
    {
        return setTimeout(sock, SO_SNDTIMEO, timeoutMs, "SO_SNDTIMEO");
    }

    // Windows 的超时是毫秒 DWORD。Linux 是 timeval。
    static bool setTimeout(SOCKET sock, int option, int timeoutMs, const char *name)
    {
        if (timeoutMs <= 0)
        {
            Log::warn(std::string(name) + " ignored non-positive timeout");
            return false;
        }

#if defined(_WIN32)
        const DWORD timeout = static_cast<DWORD>(timeoutMs);
        const int result = setsockopt(sock, SOL_SOCKET, option, reinterpret_cast<const char *>(&timeout), sizeof(timeout));
#else
        timeval timeout{};
        timeout.tv_sec = timeoutMs / 1000;
        timeout.tv_usec = (timeoutMs % 1000) * 1000;
        const int result = setsockopt(sock, SOL_SOCKET, option, &timeout, sizeof(timeout));
#endif
        if (result == SOCKET_ERROR)
        {
            Log::warn(std::string(name) + " failed: " + socketErrorText());
            return false;
        }
        return true;
    }

    static void setNoDelay(SOCKET sock)
    {
#if defined(_WIN32)
        BOOL yes = TRUE;
#else
        int yes = 1;
#endif
        if (setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&yes), sizeof(yes)) == SOCKET_ERROR)
        {
            Log::warn("TCP_NODELAY failed: " + socketErrorText());
        }
    }

    // 客户端连接服务器。ip 可以是 IPv4，也可以是主机名。
    // 失败时不关闭 sock，方便调用方在另一条线程里统一关闭。
    static bool connectToServer(SOCKET sock, const char *ip, unsigned short port)
    {
        if (ip == nullptr || ip[0] == '\0')
        {
            Log::error("connect failed: empty host");
            return false;
        }

        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;

        addrinfo *result = nullptr;
        const int gai = getaddrinfo(ip, nullptr, &hints, &result);
        if (gai != 0 || result == nullptr)
        {
            Log::error(std::string("resolve host failed: ") + ip);
            return false;
        }

        sockaddr_in serverAddr{};
        serverAddr = *reinterpret_cast<sockaddr_in *>(result->ai_addr);
        serverAddr.sin_port = htons(port);
        freeaddrinfo(result);

#if defined(_WIN32)
        const int addrLen = static_cast<int>(sizeof(serverAddr));
#else
        const socklen_t addrLen = sizeof(serverAddr);
#endif
        if (connect(sock, reinterpret_cast<sockaddr *>(&serverAddr), addrLen) == SOCKET_ERROR)
        {
            Log::error("connect failed: " + socketErrorText());
            return false;
        }

        Log::info(std::string("connect success ") + ip + ":" + std::to_string(port));
        return true;
    }

    // 服务端绑定端口并监听。
    static bool bindAndListen(SOCKET listenSock, unsigned short port, int backlog = 8)
    {
#if defined(_WIN32)
        BOOL reuse = TRUE;
#else
        int reuse = 1;
#endif
        if (setsockopt(listenSock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse)) == SOCKET_ERROR)
        {
            Log::warn("SO_REUSEADDR failed: " + socketErrorText());
        }

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);

#if defined(_WIN32)
        const int addrLen = static_cast<int>(sizeof(addr));
#else
        const socklen_t addrLen = sizeof(addr);
#endif
        if (bind(listenSock, reinterpret_cast<sockaddr *>(&addr), addrLen) == SOCKET_ERROR)
        {
            Log::error("bind failed: " + socketErrorText());
            return false;
        }

        if (listen(listenSock, backlog) == SOCKET_ERROR)
        {
            Log::error("listen failed: " + socketErrorText());
            return false;
        }
        return true;
    }

    static SOCKET acceptClient(SOCKET listenSock)
    {
        sockaddr_in clientAddr{};
#if defined(_WIN32)
        int clientAddrLen = static_cast<int>(sizeof(clientAddr));
#else
        socklen_t clientAddrLen = sizeof(clientAddr);
#endif

        const SOCKET clientSock = accept(
            listenSock,
            reinterpret_cast<sockaddr *>(&clientAddr),
            &clientAddrLen);

        if (clientSock == INVALID_SOCKET)
        {
            Log::error("accept failed: " + socketErrorText());
            return clientSock;
        }

        char ipText[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &clientAddr.sin_addr, ipText, sizeof(ipText));
        Log::info(std::string("client connected from ") + ipText);
        setNoDelay(clientSock);
        return clientSock;
    }

    // recv() 不保证一次收到完整数据。
    // 循环本身在 readExact 里，超时和断开在这里区分开。
    static bool recvAll(SOCKET sock, char *buffer, int len)
    {
        const IoStatus status = readExact(
            [&](char *dst, int want, int &n) -> IoStatus
            {
                const int ret = recv(sock, dst, want, 0);
                if (ret == 0)
                {
                    Log::info("peer disconnected");
                    return IoStatus::Closed;
                }
                if (ret == SOCKET_ERROR)
                {
                    const int err = lastSocketError();
                    if (isTimeoutError(err))
                    {
                        Log::warn("recv timeout");
                        return IoStatus::Timeout;
                    }
                    Log::error("recv failed: " + socketErrorText());
                    return IoStatus::Error;
                }
                n = ret;
                return IoStatus::Ok;
            },
            buffer,
            len);

        return status == IoStatus::Ok;
    }

    // 接收一个协议包
    // return : 成功 true, 失败 false;
    static bool recvPacket(SOCKET socketClient, Packet &packet, StreamCipher *crypto = nullptr)
    {
        PacketHeader header{};
        if (!recvAll(socketClient, reinterpret_cast<char *>(&header), sizeof(PacketHeader)))
        {
            return false;
        }

        if (header.magic != Protocol::MAGIC)
        {
            Log::warn("invalid packet magic");
            return false;
        }
        if (header.body_len < 0 || header.body_len > Protocol::kMaxBodyLen)
        {
            Log::warn("invalid body_len: " + std::to_string(header.body_len));
            return false;
        }

        packet.header = header;
        packet.body.resize(static_cast<std::size_t>(header.body_len));

        if (header.body_len > 0 &&
            !recvAll(socketClient, packet.body.data(), header.body_len))
        {
            return false;
        }

        if (crypto != nullptr && crypto->enabled())
        {
            std::vector<char> plain;
            if (!crypto->open(packet.header.cmd, packet.body, plain))
            {
                Log::warn("decrypt failed");
                return false;
            }
            packet.body = std::move(plain);
        }

        return true;
    }

    // send() 不保证一次把所有数据发出去。
    // 所以这里循环发送，直到 len 个字节全部发完。
    static bool sendAll(SOCKET sock, const char *data, int len)
    {
        int sent = 0;

        while (sent < len)
        {
#if defined(_WIN32)
            const int flags = 0;
#else
            const int flags = MSG_NOSIGNAL;
#endif
            const int ret = send(sock, data + sent, len - sent, flags);

            if (ret == SOCKET_ERROR)
            {
                const int err = lastSocketError();
                if (isTimeoutError(err))
                {
                    Log::warn("send timeout");
                }
                else
                {
                    Log::error("send failed: " + socketErrorText());
                }
                return false;
            }

            if (ret == 0)
            {
                Log::error("send returned 0");
                return false;
            }

            sent += ret;
        }

        return true;
    }

    // 发送一个协议包
    // return: 成功 true, 失败 false
    static bool sendPacket(SOCKET sock, int cmd, const std::vector<char> &body, StreamCipher *crypto = nullptr)
    {
        const std::vector<char> payload = (crypto != nullptr && crypto->enabled()) ? crypto->seal(cmd, body) : body;
        const std::vector<char> packet = Protocol::makePacket(cmd, payload);

        return sendAll(
            sock,
            packet.data(),
            static_cast<int>(packet.size()));
    }

private:
    static int lastSocketError()
    {
#if defined(_WIN32)
        return WSAGetLastError();
#else
        return errno;
#endif
    }

    static bool isTimeoutError(int err)
    {
#if defined(_WIN32)
        return err == WSAETIMEDOUT;
#else
        return err == EAGAIN || err == EWOULDBLOCK || err == ETIMEDOUT;
#endif
    }

    static std::string socketErrorText()
    {
#if defined(_WIN32)
        return std::to_string(WSAGetLastError());
#else
        return std::strerror(errno);
#endif
    }
};
