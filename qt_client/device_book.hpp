#pragma once

#include "recent_store.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// 常用设备簿（支持保存设备备注与可选的无人值守访问密钥，供主界面一键免密直连）。
struct SavedDevice
{
    std::string alias;
    bool useRelay = false;
    std::string host;
    unsigned short port = 9999;
    std::string room;
    std::string secret;
    bool useTls = false;
    std::string tlsCa;

    bool hasSecret() const { return !secret.empty(); }

    std::string displayName() const
    {
        if (!alias.empty())
        {
            return alias;
        }
        if (useRelay)
        {
            return host + ":" + std::to_string(port) + " / " + room;
        }
        return host + ":" + std::to_string(port);
    }

    std::string uniqueKey() const
    {
        return (useRelay ? "R|" : "D|") + host + "|" + std::to_string(port) + "|" + room;
    }
};

class DeviceBook
{
public:
    static std::string defaultPath()
    {
        const std::filesystem::path recent = std::filesystem::u8path(RecentStore::defaultPath());
        const std::filesystem::path parent = recent.parent_path();
        if (parent.empty())
        {
            return "remotecontrol_devices.dat";
        }
        return (parent / "remotecontrol_devices.dat").u8string();
    }

    static std::vector<SavedDevice> load(const std::string &path = defaultPath())
    {
        std::vector<SavedDevice> result;
        std::ifstream ifs(std::filesystem::u8path(path));
        if (!ifs)
        {
            return result;
        }
        std::string line;
        while (std::getline(ifs, line))
        {
            if (line.empty() || line[0] == '#')
            {
                continue;
            }
            const auto cols = splitTabs(line);
            if (cols.size() < 8)
            {
                continue;
            }
            SavedDevice d;
            d.alias = unescape(cols[0]);
            d.useRelay = (cols[1] == "1");
            d.host = unescape(cols[2]);
            d.port = static_cast<unsigned short>(std::strtoul(cols[3].c_str(), nullptr, 10));
            d.room = unescape(cols[4]);
            d.secret = unescape(cols[5]);
            d.useTls = (cols[6] == "1");
            d.tlsCa = unescape(cols[7]);
            if (!d.host.empty() && d.port > 0)
            {
                result.push_back(std::move(d));
            }
        }
        return result;
    }

    static bool saveAll(const std::vector<SavedDevice> &items, const std::string &path = defaultPath())
    {
        std::error_code ec;
        const std::filesystem::path p = std::filesystem::u8path(path);
        if (!p.parent_path().empty())
        {
            std::filesystem::create_directories(p.parent_path(), ec);
        }
        std::ofstream ofs(p, std::ios::trunc);
        if (!ofs)
        {
            return false;
        }
        ofs << "# RemoteControl saved unattended devices\n";
        for (const auto &d : items)
        {
            ofs << escape(d.alias) << '\t'
                << (d.useRelay ? "1" : "0") << '\t'
                << escape(d.host) << '\t'
                << d.port << '\t'
                << escape(d.room) << '\t'
                << escape(d.secret) << '\t'
                << (d.useTls ? "1" : "0") << '\t'
                << escape(d.tlsCa) << '\n';
        }
        return static_cast<bool>(ofs);
    }

    static void upsert(const SavedDevice &device, const std::string &path = defaultPath())
    {
        auto items = load(path);
        const std::string key = device.uniqueKey();
        items.erase(
            std::remove_if(items.begin(), items.end(), [&](const SavedDevice &x) { return x.uniqueKey() == key; }),
            items.end());
        items.insert(items.begin(), device);
        if (items.size() > 24)
        {
            items.resize(24);
        }
        saveAll(items, path);
    }

    static void removeByKey(const std::string &key, const std::string &path = defaultPath())
    {
        auto items = load(path);
        items.erase(
            std::remove_if(items.begin(), items.end(), [&](const SavedDevice &x) { return x.uniqueKey() == key; }),
            items.end());
        saveAll(items, path);
    }

    static bool renameByKey(const std::string &key, const std::string &newAlias, const std::string &path = defaultPath())
    {
        auto items = load(path);
        bool updated = false;
        for (auto &d : items)
        {
            if (d.uniqueKey() == key)
            {
                d.alias = newAlias;
                updated = true;
                break;
            }
        }
        if (updated)
        {
            saveAll(items, path);
        }
        return updated;
    }

    static void upsertFromRecent(const RecentTarget &rt, const std::string &alias, const std::string &path = defaultPath())
    {
        SavedDevice d;
        d.alias = alias;
        d.useRelay = rt.useRelay;
        d.host = rt.host;
        d.port = rt.port;
        d.room = rt.room;
        d.useTls = rt.useTls;
        d.tlsCa = rt.tlsCa;
        auto items = load(path);
        const std::string key = d.uniqueKey();
        for (auto &existing : items)
        {
            if (existing.uniqueKey() == key)
            {
                existing.alias = alias;
                saveAll(items, path);
                return;
            }
        }
        upsert(d, path);
    }

private:
    static std::string escape(const std::string &s)
    {
        std::string out;
        out.reserve(s.size());
        for (char c : s)
        {
            if (c == '\\') out += "\\\\";
            else if (c == '\t') out += "\\t";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else out.push_back(c);
        }
        return out;
    }

    static std::string unescape(const std::string &s)
    {
        std::string out;
        out.reserve(s.size());
        for (std::size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '\\' && i + 1 < s.size())
            {
                const char n = s[++i];
                if (n == 't') out.push_back('\t');
                else if (n == 'n') out.push_back('\n');
                else if (n == 'r') out.push_back('\r');
                else out.push_back(n);
            }
            else
            {
                out.push_back(s[i]);
            }
        }
        return out;
    }

    static std::vector<std::string> splitTabs(const std::string &line)
    {
        std::vector<std::string> out;
        std::size_t start = 0;
        while (start <= line.size())
        {
            const std::size_t tab = line.find('\t', start);
            if (tab == std::string::npos)
            {
                out.push_back(line.substr(start));
                break;
            }
            out.push_back(line.substr(start, tab - start));
            start = tab + 1;
        }
        return out;
    }
};
