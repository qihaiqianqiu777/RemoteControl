#pragma once

#include "log.hpp"
#include "remote_keys.hpp"

#include <algorithm>
#include <cstdlib>
#include <mutex>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <X11/extensions/XTest.h>
#endif

// 把观看端发来的坐标和按键注入本机。坐标是当前采集画面内部的像素，
// 加上采集原点后变成整个桌面的坐标。这不是反过来控制观看端。
class InputInjector
{
public:
    bool init()
    {
#if !defined(_WIN32)
        std::lock_guard<std::mutex> lock(mu_);
        display_ = XOpenDisplay(nullptr);
        if (display_ == nullptr)
        {
            Log::error("input injector failed to open X11 display");
            return false;
        }
        int eventBase = 0;
        int errorBase = 0;
        int major = 0;
        int minor = 0;
        if (!XTestQueryExtension(display_, &eventBase, &errorBase, &major, &minor))
        {
            Log::error("XTest extension is missing; remote input will not work");
            XCloseDisplay(display_);
            display_ = nullptr;
            return false;
        }
#endif
        return true;
    }

    void shutdown()
    {
#if !defined(_WIN32)
        std::lock_guard<std::mutex> lock(mu_);
        if (display_ != nullptr)
        {
            XCloseDisplay(display_);
            display_ = nullptr;
        }
#endif
    }

    void setOrigin(int x, int y)
    {
        std::lock_guard<std::mutex> lock(mu_);
        originX_ = x;
        originY_ = y;
    }

    void moveTo(int localX, int localY)
    {
        std::lock_guard<std::mutex> lock(mu_);
        const int x = originX_ + localX;
        const int y = originY_ + localY;
#if defined(_WIN32)
        int virtualX = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int virtualY = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int virtualW = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int virtualH = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (virtualW < 2)
        {
            virtualW = 2;
        }
        if (virtualH < 2)
        {
            virtualH = 2;
        }
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dx = static_cast<LONG>((x - virtualX) * 65535 / (virtualW - 1));
        input.mi.dy = static_cast<LONG>((y - virtualY) * 65535 / (virtualH - 1));
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        SendInput(1, &input, sizeof(input));
#else
        if (display_ == nullptr)
        {
            return;
        }
        XTestFakeMotionEvent(display_, DefaultScreen(display_), x, y, CurrentTime);
        XFlush(display_);
#endif
    }

    void button(int button, bool down)
    {
        std::lock_guard<std::mutex> lock(mu_);
#if defined(_WIN32)
        DWORD flag = 0;
        if (button == 1)
        {
            flag = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        }
        else if (button == 2)
        {
            flag = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
        }
        else if (button == 3)
        {
            flag = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
        }
        if (flag == 0)
        {
            return;
        }
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = flag;
        SendInput(1, &input, sizeof(input));
#else
        if (display_ == nullptr || button < 1)
        {
            return;
        }
        XTestFakeButtonEvent(display_, static_cast<unsigned int>(button), down ? True : False, CurrentTime);
        XFlush(display_);
#endif
    }

    void wheel(int delta)
    {
        if (delta == 0)
        {
            return;
        }
        std::lock_guard<std::mutex> lock(mu_);
#if defined(_WIN32)
        INPUT input{};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_WHEEL;
        input.mi.mouseData = static_cast<DWORD>(delta);
        SendInput(1, &input, sizeof(input));
#else
        if (display_ == nullptr)
        {
            return;
        }
        const unsigned int xButton = delta > 0 ? 4u : 5u;
        const int notches = std::max(1, std::abs(delta) / 120);
        for (int i = 0; i < notches; ++i)
        {
            XTestFakeButtonEvent(display_, xButton, True, CurrentTime);
            XTestFakeButtonEvent(display_, xButton, False, CurrentTime);
        }
        XFlush(display_);
#endif
    }

    void key(int key, bool down)
    {
        std::lock_guard<std::mutex> lock(mu_);
#if defined(_WIN32)
        const WORD vk = qtKeyToVirtualKey(key);
        if (vk == 0)
        {
            return;
        }
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = vk;
        input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
        SendInput(1, &input, sizeof(input));
#else
        if (display_ == nullptr)
        {
            return;
        }
        const KeySym sym = qtKeyToKeysym(key);
        if (sym == 0)
        {
            return;
        }
        const KeyCode code = XKeysymToKeycode(display_, sym);
        if (code == 0)
        {
            return;
        }
        XTestFakeKeyEvent(display_, code, down ? True : False, CurrentTime);
        XFlush(display_);
#endif
    }

private:
#if defined(_WIN32)
    static WORD qtKeyToVirtualKey(int key)
    {
        if (key >= 'A' && key <= 'Z')
        {
            return static_cast<WORD>(key);
        }
        if (key >= '0' && key <= '9')
        {
            return static_cast<WORD>(key);
        }
        switch (key)
        {
        case RemoteKey::Space:
            return VK_SPACE;
        case RemoteKey::Escape:
            return VK_ESCAPE;
        case RemoteKey::Tab:
            return VK_TAB;
        case RemoteKey::Backspace:
            return VK_BACK;
        case RemoteKey::Return:
        case RemoteKey::Enter:
            return VK_RETURN;
        case RemoteKey::Insert:
            return VK_INSERT;
        case RemoteKey::Delete:
            return VK_DELETE;
        case RemoteKey::Left:
            return VK_LEFT;
        case RemoteKey::Up:
            return VK_UP;
        case RemoteKey::Right:
            return VK_RIGHT;
        case RemoteKey::Down:
            return VK_DOWN;
        case RemoteKey::Shift:
            return VK_SHIFT;
        case RemoteKey::Control:
            return VK_CONTROL;
        case RemoteKey::Alt:
            return VK_MENU;
        case RemoteKey::Meta:
            return VK_LWIN;
        default:
            if (key >= RemoteKey::F1 && key < RemoteKey::F1 + 12)
            {
                return static_cast<WORD>(VK_F1 + (key - RemoteKey::F1));
            }
            return 0;
        }
    }
#else
    static KeySym qtKeyToKeysym(int key)
    {
        if (key >= 'A' && key <= 'Z')
        {
            return static_cast<KeySym>(XK_a + (key - 'A'));
        }
        if (key >= '0' && key <= '9')
        {
            return static_cast<KeySym>(XK_0 + (key - '0'));
        }
        switch (key)
        {
        case RemoteKey::Space:
            return XK_space;
        case RemoteKey::Escape:
            return XK_Escape;
        case RemoteKey::Tab:
            return XK_Tab;
        case RemoteKey::Backspace:
            return XK_BackSpace;
        case RemoteKey::Return:
        case RemoteKey::Enter:
            return XK_Return;
        case RemoteKey::Insert:
            return XK_Insert;
        case RemoteKey::Delete:
            return XK_Delete;
        case RemoteKey::Left:
            return XK_Left;
        case RemoteKey::Up:
            return XK_Up;
        case RemoteKey::Right:
            return XK_Right;
        case RemoteKey::Down:
            return XK_Down;
        case RemoteKey::Shift:
            return XK_Shift_L;
        case RemoteKey::Control:
            return XK_Control_L;
        case RemoteKey::Alt:
            return XK_Alt_L;
        case RemoteKey::Meta:
            return XK_Super_L;
        default:
            if (key >= RemoteKey::F1 && key < RemoteKey::F1 + 12)
            {
                return static_cast<KeySym>(XK_F1 + (key - RemoteKey::F1));
            }
            return 0;
        }
    }

    Display *display_ = nullptr;
#endif

    std::mutex mu_;
    int originX_ = 0;
    int originY_ = 0;
};
