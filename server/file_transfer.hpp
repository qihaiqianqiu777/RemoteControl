#pragma once

#include "log.hpp"
#include "protocol.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>

// 服务端文件接收器：按 viewer + transferId 隔离，防路径穿越、防重名覆盖，断线自动清理残片。
class ServerFileReceiver
{
public:
    static constexpr uint64_t kMaxFileBytes = 2ULL * 1024ULL * 1024ULL * 1024ULL; // 2 GB

    void setBaseDir(const std::string &dir)
    {
        std::lock_guard<std::mutex> lock(mu);
        baseDir = dir.empty() ? "RemoteControl_Received" : dir;
    }

    bool handleBegin(const void *ownerKey, uint32_t transferId, uint64_t totalSize, const std::string &rawName, std::string &errorOut)
    {
        if (totalSize > kMaxFileBytes)
        {
            errorOut = "文件超过 2 GB 上限";
            return false;
        }

        const std::string safeName = sanitizeFilename(rawName);
        if (safeName.empty())
        {
            errorOut = "文件名无效";
            return false;
        }

        std::lock_guard<std::mutex> lock(mu);
        std::error_code ec;
        std::filesystem::path dirPath = std::filesystem::u8path(baseDir);
        std::filesystem::create_directories(dirPath, ec);
        if (ec)
        {
            errorOut = "无法创建接收目录: " + baseDir;
            return false;
        }

        const std::filesystem::path targetPath = makeUniquePath(dirPath, safeName);
        std::filesystem::path partPath = targetPath;
        partPath += ".part";

        auto stream = std::make_unique<std::ofstream>(partPath, std::ios::binary | std::ios::trunc);
        if (!stream || !stream->is_open())
        {
            errorOut = "无法创建目标文件";
            return false;
        }

        const Key key{ownerKey, transferId};
        auto it = active.find(key);
        if (it != active.end())
        {
            it->second.stream->close();
            std::filesystem::remove(it->second.partPath, ec);
            active.erase(it);
        }

        ActiveFile state;
        state.targetPath = targetPath;
        state.partPath = partPath;
        state.expectedSize = totalSize;
        state.stream = std::move(stream);
        active.emplace(key, std::move(state));

        Log::info("receiving file: " + targetPath.u8string() + " (" + std::to_string(totalSize) + " bytes)");
        return true;
    }

    bool handleChunk(const void *ownerKey, uint32_t transferId, const char *data, std::size_t len, std::string &errorOut)
    {
        std::lock_guard<std::mutex> lock(mu);
        auto it = active.find(Key{ownerKey, transferId});
        if (it == active.end())
        {
            errorOut = "传输会话不存在";
            return false;
        }

        ActiveFile &state = it->second;
        if (state.receivedSize + len > state.expectedSize)
        {
            abortLocked(it);
            errorOut = "接收字节超出声明大小";
            return false;
        }

        if (len > 0)
        {
            state.stream->write(data, static_cast<std::streamsize>(len));
            if (!(*state.stream))
            {
                abortLocked(it);
                errorOut = "写入磁盘失败";
                return false;
            }
            state.receivedSize += len;
        }
        return true;
    }

    bool handleEnd(const void *ownerKey, uint32_t transferId, std::string &savedPathOrError)
    {
        std::lock_guard<std::mutex> lock(mu);
        auto it = active.find(Key{ownerKey, transferId});
        if (it == active.end())
        {
            savedPathOrError = "传输会话不存在";
            return false;
        }

        ActiveFile &state = it->second;
        state.stream->flush();
        state.stream->close();

        if (state.receivedSize != state.expectedSize)
        {
            abortLocked(it);
            savedPathOrError = "文件不完整";
            return false;
        }

        std::error_code ec;
        std::filesystem::rename(state.partPath, state.targetPath, ec);
        if (ec)
        {
            abortLocked(it);
            savedPathOrError = "落盘重命名失败";
            return false;
        }

        savedPathOrError = state.targetPath.u8string();
        active.erase(it);
        Log::info("file saved: " + savedPathOrError);
        return true;
    }

    void cancelAllForOwner(const void *ownerKey)
    {
        std::lock_guard<std::mutex> lock(mu);
        for (auto it = active.begin(); it != active.end();)
        {
            if (it->first.owner == ownerKey)
            {
                auto next = std::next(it);
                abortLocked(it);
                it = next;
            }
            else
            {
                ++it;
            }
        }
    }

private:
    struct Key
    {
        const void *owner = nullptr;
        uint32_t transferId = 0;

        bool operator==(const Key &other) const
        {
            return owner == other.owner && transferId == other.transferId;
        }
    };

    struct KeyHash
    {
        std::size_t operator()(const Key &k) const noexcept
        {
            return std::hash<const void *>()(k.owner) ^ (std::hash<uint32_t>()(k.transferId) << 1);
        }
    };

    struct ActiveFile
    {
        std::filesystem::path targetPath;
        std::filesystem::path partPath;
        uint64_t expectedSize = 0;
        uint64_t receivedSize = 0;
        std::unique_ptr<std::ofstream> stream;
    };

    void abortLocked(std::unordered_map<Key, ActiveFile, KeyHash>::iterator it)
    {
        if (it->second.stream && it->second.stream->is_open())
        {
            it->second.stream->close();
        }
        std::error_code ec;
        std::filesystem::remove(it->second.partPath, ec);
        active.erase(it);
    }

    static std::string sanitizeFilename(const std::string &raw)
    {
        std::filesystem::path p = std::filesystem::u8path(raw);
        std::string name = p.filename().u8string();
        std::string clean;
        clean.reserve(name.size());
        for (unsigned char ch : name)
        {
            if (ch < 32 || ch == '/' || ch == '\\' || ch == ':' || ch == '*' ||
                ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
            {
                clean.push_back('_');
            }
            else
            {
                clean.push_back(static_cast<char>(ch));
            }
        }
        if (clean == "." || clean == "..")
        {
            return {};
        }
        return clean;
    }

    static std::filesystem::path makeUniquePath(const std::filesystem::path &dir, const std::string &fileName)
    {
        std::filesystem::path base = dir / std::filesystem::u8path(fileName);
        if (!std::filesystem::exists(base))
        {
            return base;
        }
        const std::string stem = base.stem().u8string();
        const std::string ext = base.extension().u8string();
        for (int i = 1; i < 10000; ++i)
        {
            std::filesystem::path candidate = dir / std::filesystem::u8path(stem + " (" + std::to_string(i) + ")" + ext);
            if (!std::filesystem::exists(candidate))
            {
                return candidate;
            }
        }
        return base;
    }

    std::mutex mu;
    std::string baseDir = "RemoteControl_Received";
    std::unordered_map<Key, ActiveFile, KeyHash> active;
};
