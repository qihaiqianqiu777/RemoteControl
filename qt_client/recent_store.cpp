#include "recent_store.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace
{

std::string escapeField(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (char ch : text)
    {
        if (ch == '\\' || ch == '\t' || ch == '\n' || ch == '\r')
        {
            out.push_back('\\');
            if (ch == '\n')
            {
                out.push_back('n');
            }
            else if (ch == '\r')
            {
                out.push_back('r');
            }
            else
            {
                out.push_back(ch);
            }
        }
        else
        {
            out.push_back(ch);
        }
    }
    return out;
}

std::string unescapeField(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\\' && i + 1 < text.size())
        {
            const char next = text[++i];
            if (next == 'n')
            {
                out.push_back('\n');
            }
            else if (next == 'r')
            {
                out.push_back('\r');
            }
            else
            {
                out.push_back(next);
            }
        }
        else
        {
            out.push_back(text[i]);
        }
    }
    return out;
}

std::vector<std::string> splitTabs(const std::string &line)
{
    std::vector<std::string> fields;
    std::string current;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] == '\\' && i + 1 < line.size())
        {
            current.push_back(line[i]);
            current.push_back(line[++i]);
            continue;
        }
        if (line[i] == '\t')
        {
            fields.push_back(unescapeField(current));
            current.clear();
            continue;
        }
        current.push_back(line[i]);
    }
    fields.push_back(unescapeField(current));
    return fields;
}

} // namespace

std::string RecentStore::defaultPath()
{
#if defined(_WIN32)
    const char *base = std::getenv("APPDATA");
    std::string dir = base != nullptr ? base : ".";
    return dir + "\\RemoteControl\\recent_connections.txt";
#else
    const char *base = std::getenv("HOME");
    std::string dir = base != nullptr ? base : ".";
    return dir + "/.config/RemoteControl/recent_connections.txt";
#endif
}

std::vector<RecentTarget> RecentStore::load(const std::string &path)
{
    std::ifstream in(path);
    std::vector<RecentTarget> items;
    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty() || line[0] == '#')
        {
            continue;
        }
        const auto fields = splitTabs(line);
        if (fields.size() < 6 || (fields[0] != "direct" && fields[0] != "relay"))
        {
            continue;
        }
        RecentTarget item;
        item.useRelay = fields[0] == "relay";
        item.host = fields[1];
        item.port = std::atoi(fields[2].c_str());
        item.room = fields[3];
        item.useTls = fields[4] == "1";
        item.tlsCa = fields[5];
        if (item.host.empty() || item.port <= 0 || item.port > 65535)
        {
            continue;
        }
        if (item.useRelay && item.room.empty())
        {
            continue;
        }
        items.push_back(std::move(item));
    }
    return items;
}

bool RecentStore::save(const std::string &path, const std::vector<RecentTarget> &items)
{
    const auto slash = path.find_last_of("/\\");
    if (slash != std::string::npos)
    {
        std::error_code ignored;
        std::filesystem::create_directories(path.substr(0, slash), ignored);
    }

    std::ofstream out(path, std::ios::trunc);
    if (!out)
    {
        return false;
    }
    out << "# RemoteControl recent connections. Passwords are not written here.\n";
    for (const RecentTarget &item : items)
    {
        out << (item.useRelay ? "relay" : "direct") << '\t' << escapeField(item.host) << '\t' << item.port << '\t'
            << escapeField(item.room) << '\t' << (item.useTls ? '1' : '0') << '\t' << escapeField(item.tlsCa) << '\n';
    }
    return static_cast<bool>(out);
}

std::vector<RecentTarget> RecentStore::remember(const std::string &path, const RecentTarget &item)
{
    auto items = load(path);
    items.erase(std::remove_if(items.begin(), items.end(), [&](const RecentTarget &old) { return old.samePlace(item); }),
                items.end());
    items.insert(items.begin(), item);
    if (static_cast<int>(items.size()) > kMaxEntries)
    {
        items.resize(static_cast<std::size_t>(kMaxEntries));
    }
    save(path, items);
    return items;
}

std::vector<RecentTarget> RecentStore::removeAt(const std::string &path, std::size_t index)
{
    auto items = load(path);
    if (index < items.size())
    {
        items.erase(items.begin() + static_cast<std::ptrdiff_t>(index));
        save(path, items);
    }
    return items;
}
