#pragma once

#include "log.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

// Windows 系统托盘与开机自启（写入 HKCU\...\Run，无需管理员权限）。
// 非 Windows 平台编译为空实现，零侵入。
class WinServerTray
{
public:
    WinServerTray() = default;
    ~WinServerTray()
    {
        stop();
    }

    WinServerTray(const WinServerTray &) = delete;
    WinServerTray &operator=(const WinServerTray &) = delete;

    void start(
        const std::string &statusLine,
        std::function<int()> viewerCountFn,
        std::function<void()> onQuitFn)
    {
#ifdef _WIN32
        if (running.exchange(true))
        {
            return;
        }
        statusSummary = statusLine;
        getViewerCount = std::move(viewerCountFn);
        onQuit = std::move(onQuitFn);
        trayThread = std::thread([this]() { runLoop(); });
#else
        (void)statusLine;
        (void)viewerCountFn;
        (void)onQuitFn;
#endif
    }

    void stop()
    {
#ifdef _WIN32
        if (!running.exchange(false))
        {
            return;
        }
        HWND hwnd = msgHwnd.load();
        if (hwnd != nullptr)
        {
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
        }
        if (trayThread.joinable())
        {
            trayThread.join();
        }
#endif
    }

    static bool isAutostartEnabled()
    {
#ifdef _WIN32
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_READ, &key) != ERROR_SUCCESS)
        {
            return false;
        }
        DWORD type = 0;
        DWORD size = 0;
        const LONG res = RegQueryValueExW(key, kAppRegName, nullptr, &type, nullptr, &size);
        RegCloseKey(key);
        return res == ERROR_SUCCESS && type == REG_SZ && size > 0;
#else
        return false;
#endif
    }

    static bool setAutostartEnabled(bool enable)
    {
#ifdef _WIN32
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        {
            return false;
        }
        LONG res = ERROR_SUCCESS;
        if (enable)
        {
            wchar_t exePath[MAX_PATH]{};
            const DWORD len = GetModuleFileNameW(nullptr, exePath, MAX_PATH);
            if (len == 0 || len >= MAX_PATH)
            {
                RegCloseKey(key);
                return false;
            }
            const std::wstring cmd = std::wstring(L"\"") + exePath + L"\"";
            res = RegSetValueExW(
                key,
                kAppRegName,
                0,
                REG_SZ,
                reinterpret_cast<const BYTE *>(cmd.c_str()),
                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
        }
        else
        {
            res = RegDeleteValueW(key, kAppRegName);
            if (res == ERROR_FILE_NOT_FOUND)
            {
                res = ERROR_SUCCESS;
            }
        }
        RegCloseKey(key);
        return res == ERROR_SUCCESS;
#else
        (void)enable;
        return false;
#endif
    }

private:
#ifdef _WIN32
    static constexpr const wchar_t *kRunKeyPath = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    static constexpr const wchar_t *kAppRegName = L"RemoteControlServer";
    static constexpr UINT kTrayCallbackMsg = WM_APP + 101;
    static constexpr UINT kCmdToggleConsole = 1001;
    static constexpr UINT kCmdToggleAutostart = 1002;
    static constexpr UINT kCmdQuit = 1003;

    static std::wstring utf8ToWide(const std::string &utf8)
    {
        if (utf8.empty())
        {
            return {};
        }
        const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
        if (len <= 0)
        {
            return {};
        }
        std::wstring out(static_cast<std::size_t>(len), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
        return out;
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        auto *self = reinterpret_cast<WinServerTray *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE)
        {
            auto *cs = reinterpret_cast<CREATESTRUCTW *>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        if (!self)
        {
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }

        if (msg == kTrayCallbackMsg && (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU || LOWORD(lParam) == WM_LBUTTONDBLCLK))
        {
            if (LOWORD(lParam) == WM_LBUTTONDBLCLK)
            {
                self->toggleConsoleWindow();
            }
            else
            {
                self->showContextMenu(hwnd);
            }
            return 0;
        }

        if (msg == WM_COMMAND)
        {
            const UINT id = LOWORD(wParam);
            if (id == kCmdToggleConsole)
            {
                self->toggleConsoleWindow();
                return 0;
            }
            if (id == kCmdToggleAutostart)
            {
                const bool next = !isAutostartEnabled();
                if (setAutostartEnabled(next))
                {
                    Log::info(std::string("Windows autostart ") + (next ? "enabled" : "disabled"));
                }
                else
                {
                    Log::warn("failed to update Windows autostart registry key");
                }
                return 0;
            }
            if (id == kCmdQuit)
            {
                if (self->onQuit)
                {
                    self->onQuit();
                }
                DestroyWindow(hwnd);
                return 0;
            }
        }

        if (msg == WM_CLOSE)
        {
            DestroyWindow(hwnd);
            return 0;
        }
        if (msg == WM_DESTROY)
        {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    void toggleConsoleWindow()
    {
        HWND console = GetConsoleWindow();
        if (!console)
        {
            return;
        }
        const bool visible = IsWindowVisible(console) != FALSE;
        ShowWindow(console, visible ? SW_HIDE : SW_SHOW);
        if (!visible)
        {
            SetForegroundWindow(console);
        }
    }

    void showContextMenu(HWND hwnd)
    {
        HMENU menu = CreatePopupMenu();
        if (!menu)
        {
            return;
        }

        const int count = getViewerCount ? getViewerCount() : 0;
        const std::wstring info = L"RemoteServer · 在线观看端: " + std::to_wstring(count);
        AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, info.c_str());
        if (!statusSummary.empty())
        {
            const std::wstring line = utf8ToWide(statusSummary);
            AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0, line.c_str());
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

        HWND console = GetConsoleWindow();
        if (console)
        {
            const bool visible = IsWindowVisible(console) != FALSE;
            AppendMenuW(menu, MF_STRING, kCmdToggleConsole, visible ? L"隐藏控制台窗口" : L"显示控制台窗口");
        }

        const UINT autoFlags = MF_STRING | (isAutostartEnabled() ? MF_CHECKED : MF_UNCHECKED);
        AppendMenuW(menu, autoFlags, kCmdToggleAutostart, L"开机自启 (当前用户)");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kCmdQuit, L"退出 RemoteServer");

        POINT pt{};
        GetCursorPos(&pt);
        SetForegroundWindow(hwnd);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
        DestroyMenu(menu);
    }

    void runLoop()
    {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        const wchar_t *kClassName = L"RemoteControlServerTrayClass";

        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wndProc;
        wc.hInstance = hInst;
        wc.lpszClassName = kClassName;
        RegisterClassExW(&wc);

        HWND hwnd = CreateWindowExW(
            0, kClassName, L"RemoteServerTray", 0,
            0, 0, 0, 0, HWND_MESSAGE, nullptr, hInst, this);
        if (!hwnd)
        {
            running.store(false);
            return;
        }
        msgHwnd.store(hwnd);

        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd;
        nid.uID = 1;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = kTrayCallbackMsg;
        nid.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
        if (nid.hIcon == nullptr)
        {
            nid.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
        }
        wcsncpy_s(nid.szTip, L"RemoteControl Server (右键管理)", _TRUNCATE);
        Shell_NotifyIconW(NIM_ADD, &nid);

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0)
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        Shell_NotifyIconW(NIM_DELETE, &nid);
        msgHwnd.store(nullptr);
        UnregisterClassW(kClassName, hInst);
        running.store(false);
    }

    std::atomic<bool> running{false};
    std::atomic<HWND> msgHwnd{nullptr};
    std::string statusSummary;
    std::function<int()> getViewerCount;
    std::function<void()> onQuit;
    std::thread trayThread;
#endif
};
