#pragma once

#include "auth.hpp"
#include "chacha20.hpp"
#include "protocol.hpp"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// 握手成功后的会话加密。
// 包头仍是明文，方便分帧；包体是计数器 + ChaCha20 密文 + HMAC 前 16 字节。
// 主机和客户端用不同的 nonce 前缀，避免两边计数器撞车。
class StreamCipher
{
public:
    void enable(bool isHost, const std::string &secret, const uint8_t nonce[Protocol::kAuthTokenLen])
    {
        std::string label = "remote-control-session-v1";
        label.append(reinterpret_cast<const char *>(nonce), Protocol::kAuthTokenLen);
        uint8_t master[32];
        AuthCrypto::hmacSha256(secret, reinterpret_cast<const uint8_t *>(label.data()), label.size(), master);

        AuthCrypto::hmacSha256(master, 32, reinterpret_cast<const uint8_t *>("enc"), 3, encKey_);
        AuthCrypto::hmacSha256(master, 32, reinterpret_cast<const uint8_t *>("mac"), 3, macKey_);
        isHost_ = isHost;
        sendCounter_ = 0;
        recvCounter_ = 0;
        enabled_ = true;
    }

    bool enabled() const
    {
        return enabled_;
    }

    void reset()
    {
        enabled_ = false;
        sendCounter_ = 0;
        recvCounter_ = 0;
    }

    std::vector<char> seal(int cmd, const std::vector<char> &plain)
    {
        const uint64_t counter = ++sendCounter_;
        std::vector<char> out(8 + plain.size() + 16);
        store64(reinterpret_cast<uint8_t *>(out.data()), counter);

        uint8_t nonce[12];
        makeNonce(nonce, isHost_, counter);
        ChaCha20::crypt(
            encKey_,
            nonce,
            1,
            reinterpret_cast<const uint8_t *>(plain.data()),
            reinterpret_cast<uint8_t *>(out.data() + 8),
            plain.size());

        uint8_t mac[32];
        macCover(cmd, counter, out.data() + 8, plain.size(), mac);
        std::memcpy(out.data() + 8 + plain.size(), mac, 16);
        return out;
    }

    bool open(int cmd, const std::vector<char> &sealed, std::vector<char> &plain)
    {
        if (sealed.size() < 24)
        {
            return false;
        }
        const uint64_t counter = load64(reinterpret_cast<const uint8_t *>(sealed.data()));
        if (counter != recvCounter_ + 1)
        {
            return false;
        }
        const std::size_t cipherLen = sealed.size() - 24;
        uint8_t mac[32];
        macCover(cmd, counter, sealed.data() + 8, cipherLen, mac);
        if (!AuthCrypto::constantTimeEqual(
                mac,
                reinterpret_cast<const uint8_t *>(sealed.data() + 8 + cipherLen),
                16))
        {
            return false;
        }

        plain.resize(cipherLen);
        uint8_t nonce[12];
        makeNonce(nonce, !isHost_, counter);
        ChaCha20::crypt(
            encKey_,
            nonce,
            1,
            reinterpret_cast<const uint8_t *>(sealed.data() + 8),
            reinterpret_cast<uint8_t *>(plain.data()),
            cipherLen);
        recvCounter_ = counter;
        return true;
    }

private:
    static void store64(uint8_t *p, uint64_t value)
    {
        for (int i = 0; i < 8; ++i)
        {
            p[i] = static_cast<uint8_t>(value >> (8 * i));
        }
    }

    static uint64_t load64(const uint8_t *p)
    {
        uint64_t value = 0;
        for (int i = 0; i < 8; ++i)
        {
            value |= static_cast<uint64_t>(p[i]) << (8 * i);
        }
        return value;
    }

    static void makeNonce(uint8_t nonce[12], bool isHost, uint64_t counter)
    {
        std::memset(nonce, 0, 12);
        nonce[0] = isHost ? 1 : 2;
        store64(nonce + 4, counter);
    }

    void macCover(int cmd, uint64_t counter, const char *cipher, std::size_t cipherLen, uint8_t mac[32]) const
    {
        std::vector<uint8_t> covered(4 + 8 + cipherLen);
        covered[0] = static_cast<uint8_t>(cmd);
        covered[1] = static_cast<uint8_t>(cmd >> 8);
        covered[2] = static_cast<uint8_t>(cmd >> 16);
        covered[3] = static_cast<uint8_t>(cmd >> 24);
        store64(covered.data() + 4, counter);
        if (cipherLen > 0)
        {
            std::memcpy(covered.data() + 12, cipher, cipherLen);
        }
        AuthCrypto::hmacSha256(macKey_, 32, covered.data(), covered.size(), mac);
    }

    uint8_t encKey_[32]{};
    uint8_t macKey_[32]{};
    uint64_t sendCounter_ = 0;
    uint64_t recvCounter_ = 0;
    bool isHost_ = false;
    bool enabled_ = false;
};
