#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// 轻量纯 C++17 二维码生成器（ISO/IEC 18004 Byte 模式，ECC-L，自动选 Version 1~10，最大支持 271 字节 UTF-8）。
// 零第三方依赖，专为局域网 URL / 手机扫码互传设计。
class QrCodeLite
{
public:
    int size = 0;
    std::vector<uint8_t> modules; // 1 = 黑, 0 = 白

    bool get(int x, int y) const
    {
        if (x < 0 || y < 0 || x >= size || y >= size)
        {
            return false;
        }
        return modules[static_cast<std::size_t>(y * size + x)] != 0;
    }

    static QrCodeLite encodeText(const std::string &text)
    {
        // Version 1..10 (ECC-L) 参数表: {totalCodewords, ecPerBlock, numBlocksGroup1, dataPerBlock1, numBlocksGroup2, dataPerBlock2}
        struct VersionSpec
        {
            int version;
            int totalDataCodewords;
            int ecPerBlock;
            int g1Blocks;
            int g1Data;
            int g2Blocks;
            int g2Data;
        };
        static constexpr VersionSpec kSpecs[] = {
            {1, 19, 7, 1, 19, 0, 0},
            {2, 34, 10, 1, 34, 0, 0},
            {3, 55, 15, 1, 55, 0, 0},
            {4, 80, 20, 1, 80, 0, 0},
            {5, 108, 26, 1, 108, 0, 0},
            {6, 136, 18, 2, 68, 0, 0},
            {7, 156, 20, 2, 78, 0, 0},
            {8, 194, 24, 2, 97, 0, 0},
            {9, 232, 30, 2, 116, 0, 0},
            {10, 274, 18, 2, 68, 2, 69},
        };

        const std::size_t byteLen = text.size();
        const VersionSpec *chosen = nullptr;
        for (const auto &spec : kSpecs)
        {
            // Byte mode: 4 bits mode + (8 bits for v1..9, 16 bits for v10) char count + 8*len data
            const int countBits = (spec.version <= 9) ? 8 : 16;
            const int neededBits = 4 + countBits + static_cast<int>(byteLen) * 8;
            if (neededBits <= spec.totalDataCodewords * 8)
            {
                chosen = &spec;
                break;
            }
        }
        if (chosen == nullptr)
        {
            return {};
        }

        // 1. 构造数据比特流
        std::vector<uint8_t> bits;
        auto pushBits = [&](uint32_t val, int count) {
            for (int i = count - 1; i >= 0; --i)
            {
                bits.push_back(static_cast<uint8_t>((val >> i) & 1U));
            }
        };

        pushBits(0b0100, 4); // Byte mode
        pushBits(static_cast<uint32_t>(byteLen), chosen->version <= 9 ? 8 : 16);
        for (unsigned char ch : text)
        {
            pushBits(ch, 8);
        }

        const int capacityBits = chosen->totalDataCodewords * 8;
        const int terminator = std::min(4, capacityBits - static_cast<int>(bits.size()));
        pushBits(0, terminator);
        while (bits.size() % 8 != 0)
        {
            bits.push_back(0);
        }

        std::vector<uint8_t> dataCodewords;
        dataCodewords.reserve(static_cast<std::size_t>(chosen->totalDataCodewords));
        for (std::size_t i = 0; i < bits.size(); i += 8)
        {
            uint8_t b = 0;
            for (int j = 0; j < 8; ++j)
            {
                b = static_cast<uint8_t>((b << 1) | bits[i + j]);
            }
            dataCodewords.push_back(b);
        }

        uint8_t padByte = 0xEC;
        while (static_cast<int>(dataCodewords.size()) < chosen->totalDataCodewords)
        {
            dataCodewords.push_back(padByte);
            padByte = (padByte == 0xEC) ? 0x11 : 0xEC;
        }

        // 2. 分块计算 Reed-Solomon 纠错码并交织
        std::vector<std::vector<uint8_t>> dataBlocks;
        std::vector<std::vector<uint8_t>> ecBlocks;
        std::size_t offset = 0;
        const std::vector<uint8_t> gen = rsGeneratorPoly(chosen->ecPerBlock);

        auto addBlocks = [&](int numBlocks, int blockDataLen) {
            for (int b = 0; b < numBlocks; ++b)
            {
                std::vector<uint8_t> blk(dataCodewords.begin() + static_cast<std::ptrdiff_t>(offset),
                                         dataCodewords.begin() + static_cast<std::ptrdiff_t>(offset + blockDataLen));
                offset += static_cast<std::size_t>(blockDataLen);
                ecBlocks.push_back(rsComputeRemainder(blk, gen));
                dataBlocks.push_back(std::move(blk));
            }
        };
        addBlocks(chosen->g1Blocks, chosen->g1Data);
        addBlocks(chosen->g2Blocks, chosen->g2Data);

        std::vector<uint8_t> finalCodewords;
        const int maxDataLen = std::max(chosen->g1Data, chosen->g2Data);
        for (int i = 0; i < maxDataLen; ++i)
        {
            for (const auto &blk : dataBlocks)
            {
                if (i < static_cast<int>(blk.size()))
                {
                    finalCodewords.push_back(blk[static_cast<std::size_t>(i)]);
                }
            }
        }
        for (int i = 0; i < chosen->ecPerBlock; ++i)
        {
            for (const auto &ec : ecBlocks)
            {
                finalCodewords.push_back(ec[static_cast<std::size_t>(i)]);
            }
        }

        // 3. 绘制功能图形
        QrCodeLite qr;
        qr.size = chosen->version * 4 + 17;
        qr.modules.assign(static_cast<std::size_t>(qr.size * qr.size), 0);
        std::vector<uint8_t> isFunction(static_cast<std::size_t>(qr.size * qr.size), 0);

        auto setFunc = [&](int x, int y, bool dark) {
            if (x < 0 || y < 0 || x >= qr.size || y >= qr.size)
            {
                return;
            }
            const std::size_t idx = static_cast<std::size_t>(y * qr.size + x);
            qr.modules[idx] = dark ? 1 : 0;
            isFunction[idx] = 1;
        };

        drawFunctionPatterns(chosen->version, qr.size, setFunc);

        // 4. 填充数据比特
        std::size_t bitIdx = 0;
        const std::size_t totalBits = finalCodewords.size() * 8;
        for (int right = qr.size - 1; right >= 1; right -= 2)
        {
            if (right == 6)
            {
                right = 5;
            }
            for (int vert = 0; vert < qr.size; ++vert)
            {
                for (int j = 0; j < 2; ++j)
                {
                    const int x = right - j;
                    const bool upward = (((right + 1) & 2) == 0);
                    const int y = upward ? (qr.size - 1 - vert) : vert;
                    const std::size_t idx = static_cast<std::size_t>(y * qr.size + x);
                    if (isFunction[idx])
                    {
                        continue;
                    }
                    bool dark = false;
                    if (bitIdx < totalBits)
                    {
                        dark = ((finalCodewords[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1U) != 0;
                        ++bitIdx;
                    }
                    qr.modules[idx] = dark ? 1 : 0;
                }
            }
        }

        // 5. 评估 8 种掩码并选择罚分最低的
        int bestMask = 0;
        int bestPenalty = 1 << 30;
        std::vector<uint8_t> bestModules;

        for (int mask = 0; mask < 8; ++mask)
        {
            std::vector<uint8_t> candidate = qr.modules;
            applyMask(qr.size, mask, candidate, isFunction);
            drawFormatBits(qr.size, mask, candidate);
            const int penalty = computePenalty(qr.size, candidate);
            if (penalty < bestPenalty)
            {
                bestPenalty = penalty;
                bestMask = mask;
                bestModules = std::move(candidate);
            }
        }

        (void)bestMask;
        qr.modules = std::move(bestModules);
        return qr;
    }

private:
    static uint8_t gfMul(uint8_t x, uint8_t y)
    {
        uint8_t z = 0;
        for (int i = 7; i >= 0; --i)
        {
            z = static_cast<uint8_t>((z << 1) ^ ((z >> 7) * 0x1D));
            z ^= static_cast<uint8_t>(((y >> i) & 1U) * x);
        }
        return z;
    }

    static std::vector<uint8_t> rsGeneratorPoly(int degree)
    {
        std::vector<uint8_t> result(static_cast<std::size_t>(degree), 0);
        result.back() = 1;
        uint8_t root = 1;
        for (int i = 0; i < degree; ++i)
        {
            for (int j = 0; j < degree; ++j)
            {
                result[static_cast<std::size_t>(j)] = gfMul(result[static_cast<std::size_t>(j)], root);
                if (j + 1 < degree)
                {
                    result[static_cast<std::size_t>(j)] ^= result[static_cast<std::size_t>(j + 1)];
                }
            }
            root = gfMul(root, 0x02);
        }
        return result;
    }

    static std::vector<uint8_t> rsComputeRemainder(const std::vector<uint8_t> &data, const std::vector<uint8_t> &gen)
    {
        std::vector<uint8_t> result(gen.size(), 0);
        for (uint8_t b : data)
        {
            const uint8_t factor = static_cast<uint8_t>(b ^ result[0]);
            result.erase(result.begin());
            result.push_back(0);
            for (std::size_t i = 0; i < gen.size(); ++i)
            {
                result[i] ^= gfMul(gen[i], factor);
            }
        }
        return result;
    }

    static std::vector<int> alignmentPositions(int version)
    {
        if (version <= 1)
        {
            return {};
        }
        const int numAlign = version / 7 + 2;
        const int step = (version == 32) ? 26 : ((version * 4 + numAlign * 2 + 1) / (numAlign * 2 - 2)) * 2;
        std::vector<int> result;
        result.push_back(6);
        for (int pos = version * 4 + 10; static_cast<int>(result.size()) < numAlign; pos -= step)
        {
            result.insert(result.begin() + 1, pos);
        }
        return result;
    }

    template <typename SetFn>
    static void drawFunctionPatterns(int version, int size, SetFn setFunc)
    {
        // 定时线
        for (int i = 0; i < size; ++i)
        {
            setFunc(6, i, i % 2 == 0);
            setFunc(i, 6, i % 2 == 0);
        }

        // 3 个定位图形
        auto drawFinder = [&](int cx, int cy) {
            for (int dy = -4; dy <= 4; ++dy)
            {
                for (int dx = -4; dx <= 4; ++dx)
                {
                    const int dist = std::max(std::abs(dx), std::abs(dy));
                    const int xx = cx + dx;
                    const int yy = cy + dy;
                    if (xx >= 0 && xx < size && yy >= 0 && yy < size)
                    {
                        setFunc(xx, yy, dist != 2 && dist != 4);
                    }
                }
            }
        };
        drawFinder(3, 3);
        drawFinder(size - 4, 3);
        drawFinder(3, size - 4);

        // 对齐图形
        const std::vector<int> align = alignmentPositions(version);
        const std::size_t n = align.size();
        for (std::size_t i = 0; i < n; ++i)
        {
            for (std::size_t j = 0; j < n; ++j)
            {
                if ((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0))
                {
                    continue;
                }
                const int cx = align[i];
                const int cy = align[j];
                for (int dy = -2; dy <= 2; ++dy)
                {
                    for (int dx = -2; dx <= 2; ++dx)
                    {
                        const int dist = std::max(std::abs(dx), std::abs(dy));
                        setFunc(cx + dx, cy + dy, dist != 1);
                    }
                }
            }
        }

        // 预留格式信息位（先占位，后续填入真实格式位）
        for (int i = 0; i <= 5; ++i)
        {
            setFunc(8, i, false);
            setFunc(i, 8, false);
        }
        setFunc(8, 7, false);
        setFunc(8, 8, false);
        setFunc(7, 8, false);
        for (int i = 0; i < 8; ++i)
        {
            setFunc(size - 1 - i, 8, false);
        }
        for (int i = 0; i < 7; ++i)
        {
            setFunc(8, size - 7 + i, false);
        }
        setFunc(8, size - 8, true); // Dark module

        // Version >= 7 需要写入 18-bit 版本信息
        if (version >= 7)
        {
            int rem = version;
            for (int i = 0; i < 12; ++i)
            {
                rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
            }
            const int bits = (version << 12) | rem;
            for (int i = 0; i < 18; ++i)
            {
                const bool dark = ((bits >> i) & 1) != 0;
                const int a = size - 11 + (i % 3);
                const int b = i / 3;
                setFunc(a, b, dark);
                setFunc(b, a, dark);
            }
        }
    }

    static void applyMask(int size, int mask, std::vector<uint8_t> &modules, const std::vector<uint8_t> &isFunction)
    {
        for (int y = 0; y < size; ++y)
        {
            for (int x = 0; x < size; ++x)
            {
                const std::size_t idx = static_cast<std::size_t>(y * size + x);
                if (isFunction[idx])
                {
                    continue;
                }
                bool invert = false;
                switch (mask)
                {
                case 0: invert = ((x + y) % 2 == 0); break;
                case 1: invert = (y % 2 == 0); break;
                case 2: invert = (x % 3 == 0); break;
                case 3: invert = ((x + y) % 3 == 0); break;
                case 4: invert = (((x / 3) + (y / 2)) % 2 == 0); break;
                case 5: invert = ((x * y) % 2 + (x * y) % 3 == 0); break;
                case 6: invert = ((((x * y) % 2 + (x * y) % 3) % 2) == 0); break;
                case 7: invert = ((((x + y) % 2 + (x * y) % 3) % 2) == 0); break;
                default: break;
                }
                if (invert)
                {
                    modules[idx] ^= 1U;
                }
            }
        }
    }

    static void drawFormatBits(int size, int mask, std::vector<uint8_t> &modules)
    {
        // ECC-L 的格式指示符为 0b01
        const int data = (1 << 3) | mask;
        int rem = data;
        for (int i = 0; i < 10; ++i)
        {
            rem = (rem << 1) ^ ((rem >> 9) * 0x537);
        }
        const int bits = ((data << 10) | rem) ^ 0x5412;

        auto put = [&](int x, int y, bool dark) {
            modules[static_cast<std::size_t>(y * size + x)] = dark ? 1 : 0;
        };

        for (int i = 0; i <= 5; ++i)
        {
            put(8, i, ((bits >> i) & 1) != 0);
        }
        put(8, 7, ((bits >> 6) & 1) != 0);
        put(8, 8, ((bits >> 7) & 1) != 0);
        put(7, 8, ((bits >> 8) & 1) != 0);
        for (int i = 9; i < 15; ++i)
        {
            put(14 - i, 8, ((bits >> i) & 1) != 0);
        }

        for (int i = 0; i < 8; ++i)
        {
            put(size - 1 - i, 8, ((bits >> i) & 1) != 0);
        }
        for (int i = 8; i < 15; ++i)
        {
            put(8, size - 15 + i, ((bits >> i) & 1) != 0);
        }
        put(8, size - 8, true);
    }

    static int computePenalty(int size, const std::vector<uint8_t> &m)
    {
        int penalty = 0;
        // 规则 1：同行/同列连续 5 个以上同色
        for (int y = 0; y < size; ++y)
        {
            int runLen = 1;
            for (int x = 1; x < size; ++x)
            {
                if (m[static_cast<std::size_t>(y * size + x)] == m[static_cast<std::size_t>(y * size + x - 1)])
                {
                    ++runLen;
                }
                else
                {
                    if (runLen >= 5) penalty += 3 + (runLen - 5);
                    runLen = 1;
                }
            }
            if (runLen >= 5) penalty += 3 + (runLen - 5);
        }
        for (int x = 0; x < size; ++x)
        {
            int runLen = 1;
            for (int y = 1; y < size; ++y)
            {
                if (m[static_cast<std::size_t>(y * size + x)] == m[static_cast<std::size_t>((y - 1) * size + x)])
                {
                    ++runLen;
                }
                else
                {
                    if (runLen >= 5) penalty += 3 + (runLen - 5);
                    runLen = 1;
                }
            }
            if (runLen >= 5) penalty += 3 + (runLen - 5);
        }
        // 规则 2：2x2 同色块
        for (int y = 0; y < size - 1; ++y)
        {
            for (int x = 0; x < size - 1; ++x)
            {
                const uint8_t c = m[static_cast<std::size_t>(y * size + x)];
                if (c == m[static_cast<std::size_t>(y * size + x + 1)] &&
                    c == m[static_cast<std::size_t>((y + 1) * size + x)] &&
                    c == m[static_cast<std::size_t>((y + 1) * size + x + 1)])
                {
                    penalty += 3;
                }
            }
        }
        return penalty;
    }
};
