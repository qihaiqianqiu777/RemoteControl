#pragma once

#include <cctype>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <fstream>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

enum class LogLevel
{
    Debug = 0,
    Info = 1,
    Warn = 2,
    Error = 3
};

// 轻量日志：分级、时间戳、可选文件。
// 不引入 spdlog，避免再增加一个 vcpkg 依赖。
class Log
{
public:
    static void configure(const std::string &levelName, const std::string &filePath)
    {
        std::lock_guard<std::mutex> lock(mu_);
        level_ = parseLevel(levelName);
        if (file_.is_open())
        {
            file_.close();
        }
        if (!filePath.empty())
        {
            file_.open(filePath, std::ios::app);
            if (!file_.is_open())
            {
                std::cerr << "log file open failed: " << filePath << std::endl;
            }
        }
    }

    static void setLevel(LogLevel level)
    {
        std::lock_guard<std::mutex> lock(mu_);
        level_ = level;
    }

    static void write(LogLevel level, const std::string &message)
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (static_cast<int>(level) < static_cast<int>(level_))
        {
            return;
        }

        const std::string line = timestamp() + " [" + levelName(level) + "] " + message;
        std::ostream &out = (level == LogLevel::Error || level == LogLevel::Warn) ? std::cerr : std::cout;
        out << line << std::endl;
        if (file_.is_open())
        {
            file_ << line << std::endl;
        }
    }

    static void debug(const std::string &message) { write(LogLevel::Debug, message); }
    static void info(const std::string &message) { write(LogLevel::Info, message); }
    static void warn(const std::string &message) { write(LogLevel::Warn, message); }
    static void error(const std::string &message) { write(LogLevel::Error, message); }

    static std::string wideToUtf8(const std::wstring &text)
    {
        std::string out;
        out.reserve(text.size());
        for (wchar_t wc : text)
        {
            const std::uint32_t cp = static_cast<uint16_t>(wc);
            if (cp < 0x80)
            {
                out.push_back(static_cast<char>(cp));
            }
            else if (cp < 0x800)
            {
                out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
            else
            {
                out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
            }
        }
        return out;
    }

    static LogLevel parseLevel(const std::string &name)
    {
        std::string lower;
        lower.reserve(name.size());
        for (unsigned char ch : name)
        {
            lower.push_back(static_cast<char>(std::tolower(ch)));
        }
        if (lower == "debug")
            return LogLevel::Debug;
        if (lower == "warn" || lower == "warning")
            return LogLevel::Warn;
        if (lower == "error")
            return LogLevel::Error;
        return LogLevel::Info;
    }

private:
    static const char *levelName(LogLevel level)
    {
        switch (level)
        {
        case LogLevel::Debug:
            return "debug";
        case LogLevel::Warn:
            return "warn";
        case LogLevel::Error:
            return "error";
        case LogLevel::Info:
        default:
            return "info";
        }
    }

    static std::string timestamp()
    {
        const auto now = std::chrono::system_clock::now();
        const std::time_t t = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
#if defined(_WIN32)
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        char buffer[32];
        std::strftime(buffer, sizeof(buffer), "%Y-%m-%d %H:%M:%S", &tm);
        return buffer;
    }

    inline static LogLevel level_ = LogLevel::Info;
    inline static std::mutex mu_{};
    inline static std::ofstream file_{};
};

// 临时流，用来替换原来的 std::cout << ... << std::endl。
// 表达式结束时一次性写入日志。
class LogLine
{
public:
    explicit LogLine(LogLevel level) : level_(level) {}

    ~LogLine()
    {
        std::string text = ss_.str();
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        {
            text.pop_back();
        }
        if (!text.empty())
        {
            Log::write(level_, text);
        }
    }

    template <typename T>
    LogLine &operator<<(const T &value)
    {
        ss_ << value;
        return *this;
    }

    LogLine &operator<<(std::ostream &(*manip)(std::ostream &))
    {
        ss_ << manip;
        return *this;
    }

    LogLine &operator<<(std::ios_base &(*manip)(std::ios_base &))
    {
        ss_ << manip;
        return *this;
    }

private:
    LogLevel level_;
    std::ostringstream ss_;
};
