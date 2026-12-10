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
#include <fcntl.h>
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

#ifdef REMOTE_HAS_OPENSSL
#include "tls_io.hpp"
#endif

#include <string>

// TCP 收发。包头一直是明文，用来分帧；握手之后的包体才加密。
// 开了 --tls 时，读写改走 OpenSSL，调用方仍然用 sendPacket / recvPacket。
// 中继自己不加密，所以这里的 TLS 只包直连。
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
#ifdef REMOTE_HAS_OPENSSL
            if (TlsIo::has(sock))
            {
                TlsIo::close(sock);
            }
#endif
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
        if (timeoutMs < 0)
        {
            Log::warn(std::string(name) + " ignored negative timeout");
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
    // 一个字节都还没读到就超时，和读到一半才超时不是一回事：
    // 前者只是这段时间没有新包，后者说明这一帧已经不完整。
    static IoStatus recvAllStatus(SOCKET sock, char *buffer, int len, bool logIdleTimeout)
    {
        if (len < 0)
        {
            return IoStatus::Error;
        }
        int received = 0;
        while (received < len)
        {
            const int ret = transportRecv(sock, buffer + received, len - received);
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
                    if (received > 0)
                    {
                        Log::warn("recv timeout");
                        return IoStatus::Error;
                    }
                    if (logIdleTimeout)
                    {
                        Log::warn("recv timeout");
                    }
                    return IoStatus::Timeout;
                }
                Log::error("recv failed: " + socketErrorText());
                return IoStatus::Error;
            }
            if (ret < 0)
            {
                return IoStatus::Error;
            }
            received += ret;
        }
        return IoStatus::Ok;
    }

    static bool recvAll(SOCKET sock, char *buffer, int len)
    {
        return recvAllStatus(sock, buffer, len, true) == IoStatus::Ok;
    }

    // 接收一个协议包。logIdleTimeout 为 false 时，空闲超时不打日志，调用方可以继续等。
    static IoStatus recvPacketStatus(SOCKET socketClient, Packet &packet, StreamCipher *crypto = nullptr, bool logIdleTimeout = true)
    {
        PacketHeader header{};
        const IoStatus headerStatus = recvAllStatus(socketClient, reinterpret_cast<char *>(&header), sizeof(PacketHeader), logIdleTimeout);
        if (headerStatus != IoStatus::Ok)
        {
            return headerStatus;
        }

        if (header.magic != Protocol::MAGIC)
        {
            Log::warn("invalid packet magic");
            return IoStatus::Error;
        }
        if (header.body_len < 0 || header.body_len > Protocol::kMaxBodyLen)
        {
            Log::warn("invalid body_len: " + std::to_string(header.body_len));
            return IoStatus::Error;
        }

        packet.header = header;
        packet.body.resize(static_cast<std::size_t>(header.body_len));

        if (header.body_len > 0)
        {
            const IoStatus bodyStatus = recvAllStatus(socketClient, packet.body.data(), header.body_len, logIdleTimeout);
            if (bodyStatus != IoStatus::Ok)
            {
                return bodyStatus;
            }
        }

        if (crypto != nullptr && crypto->enabled())
        {
            std::vector<char> plain;
            if (!crypto->open(packet.header.cmd, packet.body, plain))
            {
                Log::warn("decrypt failed");
                return IoStatus::Error;
            }
            packet.body = std::move(plain);
        }

        return IoStatus::Ok;
    }

    // 接收一个协议包
    // return : 成功 true, 失败 false;
    static bool recvPacket(SOCKET socketClient, Packet &packet, StreamCipher *crypto = nullptr)
    {
        return recvPacketStatus(socketClient, packet, crypto, true) == IoStatus::Ok;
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
            const int ret = transportSend(sock, data + sent, len - sent, flags);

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

    // 非阻塞 connect，超时返回 false 并关闭尝试。给中继下发的直连候选用。
    static bool connectWithTimeout(SOCKET sock, const char *ip, unsigned short port, int timeoutMs)
    {
        if (ip == nullptr || ip[0] == '\0' || timeoutMs <= 0)
        {
            return false;
        }
#if defined(_WIN32)
        u_long mode = 1;
        ioctlsocket(sock, FIONBIO, &mode);
#else
        const int flags = fcntl(sock, F_GETFL, 0);
        fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        addrinfo *result = nullptr;
        if (getaddrinfo(ip, nullptr, &hints, &result) != 0 || result == nullptr)
        {
            return false;
        }
        sockaddr_in address{};
        address = *reinterpret_cast<sockaddr_in *>(result->ai_addr);
        address.sin_port = htons(port);
        freeaddrinfo(result);
#if defined(_WIN32)
        const int addrLen = static_cast<int>(sizeof(address));
#else
        const socklen_t addrLen = sizeof(address);
#endif
        const int rc = connect(sock, reinterpret_cast<sockaddr *>(&address), addrLen);
        if (rc == 0)
        {
#if defined(_WIN32)
            mode = 0;
            ioctlsocket(sock, FIONBIO, &mode);
#else
            fcntl(sock, F_SETFL, flags);
#endif
            return true;
        }
#if defined(_WIN32)
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(sock, &fds);
        timeval tv{};
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;
        const int ready = select(0, nullptr, &fds, nullptr, &tv);
#else
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(sock, &fds);
        timeval tv{};
        tv.tv_sec = timeoutMs / 1000;
        tv.tv_usec = (timeoutMs % 1000) * 1000;
        const int ready = select(static_cast<int>(sock) + 1, nullptr, &fds, nullptr, &tv);
#endif
#if defined(_WIN32)
        mode = 0;
        ioctlsocket(sock, FIONBIO, &mode);
#else
        fcntl(sock, F_SETFL, flags);
#endif
        if (ready <= 0)
        {
            return false;
        }
        int soError = 0;
#if defined(_WIN32)
        int soLen = sizeof(soError);
#else
        socklen_t soLen = sizeof(soError);
#endif
        getsockopt(sock, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&soError), &soLen);
        return soError == 0;
    }

private:
    static int transportRecv(SOCKET sock, char *dst, int want)
    {
#ifdef REMOTE_HAS_OPENSSL
        if (TlsIo::has(sock))
        {
            return TlsIo::read(sock, dst, want);
        }
#endif
        return recv(sock, dst, want, 0);
    }

    static int transportSend(SOCKET sock, const char *data, int len, int flags)
    {
#ifdef REMOTE_HAS_OPENSSL
        (void)flags;
        if (TlsIo::has(sock))
        {
            return TlsIo::write(sock, data, len);
        }
#endif
        return send(sock, data, len, flags);
    }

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
