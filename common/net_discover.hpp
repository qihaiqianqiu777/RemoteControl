#pragma once

#include "log.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SOCKET = int;
#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif
#endif

// STUN Binding 和 UPnP 发现。查到的结果只用于日志和可选的端口映射。
// 这里没有把视频改成 UDP，也没有第二张网可以验证打洞。

class NetDiscover
{
public:
    struct MappedAddress
    {
        std::string ip;
        unsigned short port = 0;
        bool ok = false;
    };

    static std::string primaryIPv4()
    {
#if defined(_WIN32)
        char name[256]{};
        if (gethostname(name, sizeof(name)) != 0)
        {
            return "127.0.0.1";
        }
        addrinfo hints{};
        hints.ai_family = AF_INET;
        addrinfo *result = nullptr;
        if (getaddrinfo(name, nullptr, &hints, &result) != 0 || result == nullptr)
        {
            return "127.0.0.1";
        }
        char text[INET_ADDRSTRLEN] = {};
        inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in *>(result->ai_addr)->sin_addr, text, sizeof(text));
        freeaddrinfo(result);
        return text[0] == '\0' ? "127.0.0.1" : std::string(text);
#else
        ifaddrs *list = nullptr;
        if (getifaddrs(&list) != 0)
        {
            return "127.0.0.1";
        }
        std::string found = "127.0.0.1";
        for (ifaddrs *item = list; item != nullptr; item = item->ifa_next)
        {
            if (item->ifa_addr == nullptr || item->ifa_addr->sa_family != AF_INET)
            {
                continue;
            }
            const auto *addr = reinterpret_cast<sockaddr_in *>(item->ifa_addr);
            char text[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &addr->sin_addr, text, sizeof(text));
            if (std::strcmp(text, "127.0.0.1") != 0)
            {
                found = text;
                break;
            }
        }
        freeifaddrs(list);
        return found;
#endif
    }

    // 解析一条 STUN Binding Success。失败返回 ok=false。事务 ID 不校验。
    static MappedAddress parseStunBindingResponse(const uint8_t *data, std::size_t size)
    {
        MappedAddress mapped;
        if (data == nullptr || size < 20 || data[0] != 0x01 || data[1] != 0x01)
        {
            return mapped;
        }
        std::size_t offset = 20;
        while (offset + 4 <= size)
        {
            const uint16_t type = static_cast<uint16_t>((data[offset] << 8) | data[offset + 1]);
            const uint16_t length = static_cast<uint16_t>((data[offset + 2] << 8) | data[offset + 3]);
            offset += 4;
            if (offset + length > size)
            {
                break;
            }
            if ((type == 0x0020 || type == 0x0001) && length >= 8 && data[offset + 1] == 0x01)
            {
                uint16_t port = static_cast<uint16_t>((data[offset + 2] << 8) | data[offset + 3]);
                uint32_t address = (static_cast<uint32_t>(data[offset + 4]) << 24) |
                                   (static_cast<uint32_t>(data[offset + 5]) << 16) |
                                   (static_cast<uint32_t>(data[offset + 6]) << 8) |
                                   static_cast<uint32_t>(data[offset + 7]);
                if (type == 0x0020)
                {
                    port = static_cast<uint16_t>(port ^ 0x2112);
                    address ^= 0x2112A442u;
                }
                mapped.port = port;
                mapped.ip = std::to_string((address >> 24) & 0xFF) + "." +
                            std::to_string((address >> 16) & 0xFF) + "." +
                            std::to_string((address >> 8) & 0xFF) + "." +
                            std::to_string(address & 0xFF);
                mapped.ok = true;
                return mapped;
            }
            offset += length + (4 - (length % 4)) % 4;
        }
        return mapped;
    }

    static MappedAddress stunBinding(const std::string &host, unsigned short port, int timeoutMs)
    {
        MappedAddress mapped;
        const SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock == INVALID_SOCKET)
        {
            return mapped;
        }
#if defined(_WIN32)
        const DWORD timeout = static_cast<DWORD>(timeoutMs);
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout), sizeof(timeout));
#else
        timeval timeout{};
        timeout.tv_sec = timeoutMs / 1000;
        timeout.tv_usec = (timeoutMs % 1000) * 1000;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif
        addrinfo hints{};
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo *result = nullptr;
        if (getaddrinfo(host.c_str(), nullptr, &hints, &result) != 0 || result == nullptr)
        {
            closeUdp(sock);
            return mapped;
        }
        sockaddr_in remote{};
        remote = *reinterpret_cast<sockaddr_in *>(result->ai_addr);
        remote.sin_port = htons(port);
        freeaddrinfo(result);

        uint8_t request[20] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42};
        for (int i = 8; i < 20; ++i)
        {
            request[i] = static_cast<uint8_t>(i * 17);
        }
        sendto(sock, reinterpret_cast<char *>(request), sizeof(request), 0, reinterpret_cast<sockaddr *>(&remote), sizeof(remote));
        uint8_t response[512];
        const int got = recvfrom(sock, reinterpret_cast<char *>(response), sizeof(response), 0, nullptr, nullptr);
        closeUdp(sock);
        if (got < 20)
        {
            return mapped;
        }
        return parseStunBindingResponse(response, static_cast<std::size_t>(got));
    }

    // 从 SSDP 响应里取出 LOCATION。没有就返回空字符串。
    static std::string parseSsdpLocation(const std::string &response)
    {
        const std::string key = "LOCATION:";
        auto pos = response.find(key);
        if (pos == std::string::npos)
        {
            pos = response.find("Location:");
        }
        if (pos == std::string::npos)
        {
            return {};
        }
        pos = response.find(':', pos);
        if (pos == std::string::npos)
        {
            return {};
        }
        ++pos;
        while (pos < response.size() && (response[pos] == ' ' || response[pos] == '\t'))
        {
            ++pos;
        }
        const auto end = response.find("\r\n", pos);
        if (end == std::string::npos)
        {
            return response.substr(pos);
        }
        return response.substr(pos, end - pos);
    }

    // 在设备描述 XML 里找第一个 controlURL。
    static std::string parseControlUrl(const std::string &xml)
    {
        const std::string open = "<controlURL>";
        const auto start = xml.find(open);
        if (start == std::string::npos)
        {
            return {};
        }
        const auto from = start + open.size();
        const auto end = xml.find("</controlURL>", from);
        if (end == std::string::npos)
        {
            return {};
        }
        return xml.substr(from, end - from);
    }

    // 发 SSDP M-SEARCH。没有网关就返回空。本环境通常没有 IGD。
    static std::string discoverGateway(int timeoutMs)
    {
        const SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (sock == INVALID_SOCKET)
        {
            return {};
        }
#if defined(_WIN32)
        const DWORD timeout = static_cast<DWORD>(timeoutMs);
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout), sizeof(timeout));
#else
        timeval timeout{};
        timeout.tv_sec = timeoutMs / 1000;
        timeout.tv_usec = (timeoutMs % 1000) * 1000;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif
        const char *search =
            "M-SEARCH * HTTP/1.1\r\n"
            "HOST: 239.255.255.250:1900\r\n"
            "MAN: \"ssdp:discover\"\r\n"
            "MX: 1\r\n"
            "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
            "\r\n";
        sockaddr_in group{};
        group.sin_family = AF_INET;
        group.sin_port = htons(1900);
        inet_pton(AF_INET, "239.255.255.250", &group.sin_addr);
        sendto(sock, search, static_cast<int>(std::strlen(search)), 0, reinterpret_cast<sockaddr *>(&group), sizeof(group));
        char buffer[2048];
        const int got = recvfrom(sock, buffer, sizeof(buffer) - 1, 0, nullptr, nullptr);
        closeUdp(sock);
        if (got <= 0)
        {
            return {};
        }
        buffer[got] = '\0';
        return parseSsdpLocation(buffer);
    }

private:
    static void closeUdp(SOCKET sock)
    {
#if defined(_WIN32)
        closesocket(sock);
#else
        ::close(sock);
#endif
    }
};
