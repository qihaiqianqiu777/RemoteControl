#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

// IETF ChaCha20。计数器是 32 位块计数，nonce 是 12 字节。
class ChaCha20
{
public:
    static void crypt(
        const uint8_t key[32],
        const uint8_t nonce[12],
        uint32_t counter,
        const uint8_t *input,
        uint8_t *output,
        std::size_t length)
    {
        std::size_t offset = 0;
        while (offset < length)
        {
            uint8_t block[64];
            blockBytes(key, nonce, counter, block);
            const std::size_t n = std::min<std::size_t>(64, length - offset);
            for (std::size_t i = 0; i < n; ++i)
            {
                const uint8_t src = input != nullptr ? input[offset + i] : 0;
                output[offset + i] = static_cast<uint8_t>(src ^ block[i]);
            }
            ++counter;
            offset += n;
        }
    }

private:
    static uint32_t load32(const uint8_t *p)
    {
        return static_cast<uint32_t>(p[0]) |
               (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }

    static void store32(uint8_t *p, uint32_t value)
    {
        p[0] = static_cast<uint8_t>(value);
        p[1] = static_cast<uint8_t>(value >> 8);
        p[2] = static_cast<uint8_t>(value >> 16);
        p[3] = static_cast<uint8_t>(value >> 24);
    }

    static uint32_t rotl(uint32_t value, int bits)
    {
        return (value << bits) | (value >> (32 - bits));
    }

    static void quarter(uint32_t &a, uint32_t &b, uint32_t &c, uint32_t &d)
    {
        a += b;
        d ^= a;
        d = rotl(d, 16);
        c += d;
        b ^= c;
        b = rotl(b, 12);
        a += b;
        d ^= a;
        d = rotl(d, 8);
        c += d;
        b ^= c;
        b = rotl(b, 7);
    }

    static void blockBytes(const uint8_t key[32], const uint8_t nonce[12], uint32_t counter, uint8_t out[64])
    {
        uint32_t state[16] = {
            0x61707865u, 0x3320646eu, 0x79622d32u, 0x6b206574u,
            load32(key + 0), load32(key + 4), load32(key + 8), load32(key + 12),
            load32(key + 16), load32(key + 20), load32(key + 24), load32(key + 28),
            counter, load32(nonce + 0), load32(nonce + 4), load32(nonce + 8)};
        uint32_t working[16];
        std::memcpy(working, state, sizeof(state));

        for (int i = 0; i < 10; ++i)
        {
            quarter(working[0], working[4], working[8], working[12]);
            quarter(working[1], working[5], working[9], working[13]);
            quarter(working[2], working[6], working[10], working[14]);
            quarter(working[3], working[7], working[11], working[15]);
            quarter(working[0], working[5], working[10], working[15]);
            quarter(working[1], working[6], working[11], working[12]);
            quarter(working[2], working[7], working[8], working[13]);
            quarter(working[3], working[4], working[9], working[14]);
        }

        for (int i = 0; i < 16; ++i)
        {
            store32(out + i * 4, working[i] + state[i]);
        }
    }
};
