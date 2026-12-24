#pragma once

#include "log.hpp"
#include "protocol.hpp"

#include <cstdint>
#include <mutex>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cstdio>
#endif

// 服务端双向文本剪贴板同步（防回环）。
// Windows 使用原生 Win32 Clipboard API；Linux 通过 xclip 轻量读写（未安装时静默跳过）。
class ServerClipboard
{
public:
    // 收到远端观看端发来的剪贴板文本后写入本机，同时记录 lastSynced 防止回传死循环
    void applyRemoteText(const std::string &utf8)
    {
        if (utf8.empty() || utf8.size() > Protocol::kMaxClipboardBytes)
        {
            return;
        }
        std::lock_guard<std::mutex> lock(mu);
        if (utf8 == lastSynced)
        {
            return;
        }
        if (writeSystemClipboard(utf8))
        {
            lastSynced = utf8;
#ifdef _WIN32
            lastSeq = GetClipboardSequenceNumber();
#endif
        }
    }

    // 轮询本机剪贴板是否有新变化；有变化时返回 true 并填充 outUtf8
    bool pollLocalChange(std::string &outUtf8)
    {
        std::lock_guard<std::mutex> lock(mu);
#ifdef _WIN32
        const DWORD seq = GetClipboardSequenceNumber();
        if (seq == lastSeq)
        {
            return false;
        }
        lastSeq = seq;
#endif
        std::string current;
        if (!readSystemClipboard(current))
        {
            return false;
        }
        if (current.empty() || current.size() > Protocol::kMaxClipboardBytes || current == lastSynced)
        {
            return false;
        }
        lastSynced = current;
        outUtf8 = std::move(current);
        return true;
    }

private:
    static bool readSystemClipboard(std::string &outUtf8)
    {
#ifdef _WIN32
        if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(nullptr))
        {
            return false;
        }
        HANDLE hData = GetClipboardData(CF_UNICODETEXT);
        bool ok = false;
        if (hData != nullptr)
        {
            const wchar_t *wide = static_cast<const wchar_t *>(GlobalLock(hData));
            if (wide != nullptr)
            {
                const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
                if (needed > 1)
                {
                    outUtf8.resize(static_cast<std::size_t>(needed - 1));
                    WideCharToMultiByte(CP_UTF8, 0, wide, -1, outUtf8.data(), needed - 1, nullptr, nullptr);
                    ok = true;
                }
                GlobalUnlock(hData);
            }
        }
        CloseClipboard();
        return ok;
#else
        FILE *pipe = popen("xclip -o -selection clipboard 2>/dev/null", "r");
        if (!pipe)
        {
            return false;
        }
        outUtf8.clear();
        char buf[4096];
        while (std::size_t n = std::fread(buf, 1, sizeof(buf), pipe))
        {
            if (outUtf8.size() + n > Protocol::kMaxClipboardBytes)
            {
                pclose(pipe);
                return false;
            }
            outUtf8.append(buf, n);
        }
        return pclose(pipe) == 0 && !outUtf8.empty();
#endif
    }

    static bool writeSystemClipboard(const std::string &utf8)
    {
#ifdef _WIN32
        const int wideLen = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (wideLen <= 0)
        {
            return false;
        }
        if (!OpenClipboard(nullptr))
        {
            return false;
        }
        EmptyClipboard();
        HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, static_cast<std::size_t>(wideLen + 1) * sizeof(wchar_t));
        if (!hMem)
        {
            CloseClipboard();
            return false;
        }
        wchar_t *dst = static_cast<wchar_t *>(GlobalLock(hMem));
        if (!dst)
        {
            GlobalFree(hMem);
            CloseClipboard();
            return false;
        }
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), dst, wideLen);
        dst[wideLen] = L'\0';
        GlobalUnlock(hMem);

        if (SetClipboardData(CF_UNICODETEXT, hMem) == nullptr)
        {
            GlobalFree(hMem);
            CloseClipboard();
            return false;
        }
        CloseClipboard();
        return true;
#else
        FILE *pipe = popen("xclip -i -selection clipboard 2>/dev/null", "w");
        if (!pipe)
        {
            return false;
        }
        std::fwrite(utf8.data(), 1, utf8.size(), pipe);
        return pclose(pipe) == 0;
#endif
    }

    std::mutex mu;
    std::string lastSynced;
#ifdef _WIN32
    DWORD lastSeq = 0;
#endif
};
