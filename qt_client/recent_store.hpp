#pragma once

#include <string>
#include <vector>

// 连接页上的“最近连接”。只记地址和方式，接口里没有密钥字段，
// 这样调用方没法把共享密钥写进这个文件。

struct RecentTarget
{
    bool useRelay = false;
    std::string host;
    int port = 9999;
    std::string room;
    bool useTls = false;
    std::string tlsCa;

    bool samePlace(const RecentTarget &other) const
    {
        return useRelay == other.useRelay && host == other.host && port == other.port && room == other.room &&
               useTls == other.useTls && tlsCa == other.tlsCa;
    }
};

class RecentStore
{
public:
    static constexpr int kMaxEntries = 8;

    static std::string defaultPath();
    static std::vector<RecentTarget> load(const std::string &path);
    static bool save(const std::string &path, const std::vector<RecentTarget> &items);
    // 相同的一条移到最前，超过 kMaxEntries 丢掉最旧的。
    static std::vector<RecentTarget> remember(const std::string &path, const RecentTarget &item);
    static std::vector<RecentTarget> removeAt(const std::string &path, std::size_t index);
};
