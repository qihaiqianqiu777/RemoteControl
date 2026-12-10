#pragma once

#if defined(_WIN32)
#define _CRT_RAND_S
#endif

#include "auth.hpp"
#include "log.hpp"
#include "protocol.hpp"
#include "socket_utils.hpp"
#include "stream_crypto.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <cerrno>
#include <sys/random.h>
#endif

// 启动时的共享密钥握手。
//
// 1. 服务端发 32 字节随机 nonce（CMD_AUTH_CHALLENGE）
// 2. 客户端回 HMAC-SHA256(secret, nonce)（CMD_AUTH_RESPONSE）
// 3. 服务端用同样的密钥计算并做常量时间比较
//
// 密钥不会出现在数据包里。没有密钥的连接在发画面之前就被关掉。
// AUTH_OK 之后 StreamCipher 用这次 nonce 派生会话密钥，后面的包体不再是明文。

class AuthSession
{
public:
    static bool authenticateServer(SOCKET client, const std::string &secret, StreamCipher &crypto)
    {
        uint8_t nonce[Protocol::kAuthTokenLen];
        if (!fillRandom(nonce, sizeof(nonce)))
        {
            Log::error("failed to generate auth nonce");
            return false;
        }

        const std::vector<char> challenge(
            reinterpret_cast<const char *>(nonce),
            reinterpret_cast<const char *>(nonce) + sizeof(nonce));

        if (!SocketUtils::sendPacket(client, CMD_AUTH_CHALLENGE, challenge))
        {
            Log::warn("failed to send auth challenge");
            return false;
        }

        Packet response;
        if (!SocketUtils::recvPacket(client, response))
        {
            Log::warn("no auth response");
            return false;
        }

        if (response.header.cmd != CMD_AUTH_RESPONSE ||
            response.body.size() != Protocol::kAuthTokenLen)
        {
            SocketUtils::sendPacket(client, CMD_AUTH_FAIL, {});
            Log::warn("rejected auth response");
            return false;
        }

        uint8_t expected[Protocol::kAuthTokenLen];
        AuthCrypto::hmacSha256(
            secret,
            nonce,
            sizeof(nonce),
            expected);

        const bool match = AuthCrypto::constantTimeEqual(
            expected,
            reinterpret_cast<const uint8_t *>(response.body.data()),
            Protocol::kAuthTokenLen);

        if (!match)
        {
            SocketUtils::sendPacket(client, CMD_AUTH_FAIL, {});
            Log::warn("auth failed");
            return false;
        }

        if (!SocketUtils::sendPacket(client, CMD_AUTH_OK, {}))
        {
            Log::warn("failed to send auth ok");
            return false;
        }

        crypto.enable(true, secret, nonce);
        return true;
    }

    static bool authenticateClient(SOCKET server, const std::string &secret, StreamCipher &crypto)
    {
        Packet challenge;
        if (!SocketUtils::recvPacket(server, challenge))
        {
            Log::warn("did not receive auth challenge");
            return false;
        }

        if (challenge.header.cmd != CMD_AUTH_CHALLENGE ||
            challenge.body.size() != Protocol::kAuthTokenLen)
        {
            Log::warn("unexpected handshake packet");
            return false;
        }

        uint8_t mac[Protocol::kAuthTokenLen];
        AuthCrypto::hmacSha256(
            secret,
            reinterpret_cast<const uint8_t *>(challenge.body.data()),
            challenge.body.size(),
            mac);

        const std::vector<char> body(
            reinterpret_cast<const char *>(mac),
            reinterpret_cast<const char *>(mac) + sizeof(mac));

        if (!SocketUtils::sendPacket(server, CMD_AUTH_RESPONSE, body))
        {
            Log::warn("failed to send auth response");
            return false;
        }

        Packet reply;
        if (!SocketUtils::recvPacket(server, reply))
        {
            Log::warn("no auth result");
            return false;
        }

        if (reply.header.cmd != CMD_AUTH_OK)
        {
            Log::warn("server rejected the shared secret");
            return false;
        }

        crypto.enable(false, secret, reinterpret_cast<const uint8_t *>(challenge.body.data()));
        return true;
    }

private:
    static bool fillRandom(uint8_t *dst, std::size_t n)
    {
#if defined(_WIN32)
        std::size_t offset = 0;
        while (offset < n)
        {
            unsigned int value = 0;
            if (rand_s(&value) != 0)
            {
                return false;
            }
            const std::size_t chunk = std::min(sizeof(value), n - offset);
            std::memcpy(dst + offset, &value, chunk);
            offset += chunk;
        }
        return true;
#else
        std::size_t offset = 0;
        while (offset < n)
        {
            const ssize_t got = getrandom(dst + offset, n - offset, 0);
            if (got < 0)
            {
                if (errno == EINTR)
                {
                    continue;
                }
                return false;
            }
            offset += static_cast<std::size_t>(got);
        }
        return true;
#endif
    }
};
