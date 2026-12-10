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

    // modifiers 使用和 Qt::KeyboardModifier 相同的位，目前只认小键盘。
    void key(int key, bool down, int modifiers = 0)
    {
        std::lock_guard<std::mutex> lock(mu_);
        const ResolvedRemoteKey resolved = resolveRemoteKey(key, modifiers);
        if (resolved.kind == RemoteKeyKind::Unmapped)
        {
            return;
        }
#if defined(_WIN32)
        const WORD vk = toVirtualKey(resolved);
        if (vk == 0)
        {
            return;
        }
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = vk;
        input.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
        if (needsExtendedFlag(resolved))
        {
            input.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        }
        SendInput(1, &input, sizeof(input));
#else
        if (display_ == nullptr)
        {
            return;
        }
        const KeySym sym = toKeysym(resolved);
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
    static WORD toVirtualKey(const ResolvedRemoteKey &key)
    {
        if (key.kind == RemoteKeyKind::Letter)
        {
            return static_cast<WORD>(key.value);
        }
        if (key.kind == RemoteKeyKind::Digit)
        {
            if (key.numpad)
            {
                return static_cast<WORD>(VK_NUMPAD0 + (key.value - '0'));
            }
            return static_cast<WORD>(key.value);
        }
        switch (key.named)
        {
        case RemoteNamedKey::Space:
            return VK_SPACE;
        case RemoteNamedKey::Escape:
            return VK_ESCAPE;
        case RemoteNamedKey::Tab:
            return VK_TAB;
        case RemoteNamedKey::Backspace:
            return VK_BACK;
        case RemoteNamedKey::Return:
        case RemoteNamedKey::KpEnter:
            return VK_RETURN;
        case RemoteNamedKey::Insert:
            return VK_INSERT;
        case RemoteNamedKey::Delete:
            return VK_DELETE;
        case RemoteNamedKey::Home:
            return VK_HOME;
        case RemoteNamedKey::End:
            return VK_END;
        case RemoteNamedKey::Left:
            return VK_LEFT;
        case RemoteNamedKey::Up:
            return VK_UP;
        case RemoteNamedKey::Right:
            return VK_RIGHT;
        case RemoteNamedKey::Down:
            return VK_DOWN;
        case RemoteNamedKey::PageUp:
            return VK_PRIOR;
        case RemoteNamedKey::PageDown:
            return VK_NEXT;
        case RemoteNamedKey::Shift:
            return VK_SHIFT;
        case RemoteNamedKey::Control:
            return VK_CONTROL;
        case RemoteNamedKey::Alt:
            return VK_MENU;
        case RemoteNamedKey::Meta:
            return VK_LWIN;
        case RemoteNamedKey::CapsLock:
            return VK_CAPITAL;
        case RemoteNamedKey::NumLock:
            return VK_NUMLOCK;
        case RemoteNamedKey::ScrollLock:
            return VK_SCROLL;
        case RemoteNamedKey::Print:
            return VK_SNAPSHOT;
        case RemoteNamedKey::Pause:
            return VK_PAUSE;
        case RemoteNamedKey::Menu:
            return VK_APPS;
        case RemoteNamedKey::Comma:
            return VK_OEM_COMMA;
        case RemoteNamedKey::Period:
            return VK_OEM_PERIOD;
        case RemoteNamedKey::Slash:
            return VK_OEM_2;
        case RemoteNamedKey::Semicolon:
            return VK_OEM_1;
        case RemoteNamedKey::Apostrophe:
            return VK_OEM_7;
        case RemoteNamedKey::Minus:
            return VK_OEM_MINUS;
        case RemoteNamedKey::Equal:
            return VK_OEM_PLUS;
        case RemoteNamedKey::BracketLeft:
            return VK_OEM_4;
        case RemoteNamedKey::BracketRight:
            return VK_OEM_6;
        case RemoteNamedKey::Backslash:
            return VK_OEM_5;
        case RemoteNamedKey::Grave:
            return VK_OEM_3;
        case RemoteNamedKey::KpAdd:
            return VK_ADD;
        case RemoteNamedKey::KpSubtract:
            return VK_SUBTRACT;
        case RemoteNamedKey::KpMultiply:
            return VK_MULTIPLY;
        case RemoteNamedKey::KpDivide:
            return VK_DIVIDE;
        case RemoteNamedKey::KpDecimal:
            return VK_DECIMAL;
        case RemoteNamedKey::F:
            if (key.value >= 1 && key.value <= 24)
            {
                return static_cast<WORD>(VK_F1 + key.value - 1);
            }
            return 0;
        }
        return 0;
    }

    // 方向键、导航键和小键盘回车/除号要带扩展标志，否则会被当成小键盘区。
    static bool needsExtendedFlag(const ResolvedRemoteKey &key)
    {
        if (key.kind != RemoteKeyKind::Named)
        {
            return false;
        }
        switch (key.named)
        {
        case RemoteNamedKey::Insert:
        case RemoteNamedKey::Delete:
        case RemoteNamedKey::Home:
        case RemoteNamedKey::End:
        case RemoteNamedKey::Left:
        case RemoteNamedKey::Up:
        case RemoteNamedKey::Right:
        case RemoteNamedKey::Down:
        case RemoteNamedKey::PageUp:
        case RemoteNamedKey::PageDown:
        case RemoteNamedKey::KpEnter:
        case RemoteNamedKey::KpDivide:
        case RemoteNamedKey::Print:
            return true;
        default:
            return false;
        }
    }
#else
    static KeySym toKeysym(const ResolvedRemoteKey &key)
    {
        if (key.kind == RemoteKeyKind::Letter)
        {
            return static_cast<KeySym>(XK_a + (key.value - 'A'));
        }
        if (key.kind == RemoteKeyKind::Digit)
        {
            if (key.numpad)
            {
                return static_cast<KeySym>(XK_KP_0 + (key.value - '0'));
            }
            return static_cast<KeySym>(XK_0 + (key.value - '0'));
        }
        switch (key.named)
        {
        case RemoteNamedKey::Space:
            return XK_space;
        case RemoteNamedKey::Escape:
            return XK_Escape;
        case RemoteNamedKey::Tab:
            return XK_Tab;
        case RemoteNamedKey::Backspace:
            return XK_BackSpace;
        case RemoteNamedKey::Return:
            return XK_Return;
        case RemoteNamedKey::KpEnter:
            return XK_KP_Enter;
        case RemoteNamedKey::Insert:
            return XK_Insert;
        case RemoteNamedKey::Delete:
            return XK_Delete;
        case RemoteNamedKey::Home:
            return XK_Home;
        case RemoteNamedKey::End:
            return XK_End;
        case RemoteNamedKey::Left:
            return XK_Left;
        case RemoteNamedKey::Up:
            return XK_Up;
        case RemoteNamedKey::Right:
            return XK_Right;
        case RemoteNamedKey::Down:
            return XK_Down;
        case RemoteNamedKey::PageUp:
            return XK_Page_Up;
        case RemoteNamedKey::PageDown:
            return XK_Page_Down;
        case RemoteNamedKey::Shift:
            return XK_Shift_L;
        case RemoteNamedKey::Control:
            return XK_Control_L;
        case RemoteNamedKey::Alt:
            return XK_Alt_L;
        case RemoteNamedKey::Meta:
            return XK_Super_L;
        case RemoteNamedKey::CapsLock:
            return XK_Caps_Lock;
        case RemoteNamedKey::NumLock:
            return XK_Num_Lock;
        case RemoteNamedKey::ScrollLock:
            return XK_Scroll_Lock;
        case RemoteNamedKey::Print:
            return XK_Print;
        case RemoteNamedKey::Pause:
            return XK_Pause;
        case RemoteNamedKey::Menu:
            return XK_Menu;
        case RemoteNamedKey::Comma:
            return XK_comma;
        case RemoteNamedKey::Period:
            return XK_period;
        case RemoteNamedKey::Slash:
            return XK_slash;
        case RemoteNamedKey::Semicolon:
            return XK_semicolon;
        case RemoteNamedKey::Apostrophe:
            return XK_apostrophe;
        case RemoteNamedKey::Minus:
            return XK_minus;
        case RemoteNamedKey::Equal:
            return XK_equal;
        case RemoteNamedKey::BracketLeft:
            return XK_bracketleft;
        case RemoteNamedKey::BracketRight:
            return XK_bracketright;
        case RemoteNamedKey::Backslash:
            return XK_backslash;
        case RemoteNamedKey::Grave:
            return XK_grave;
        case RemoteNamedKey::KpAdd:
            return XK_KP_Add;
        case RemoteNamedKey::KpSubtract:
            return XK_KP_Subtract;
        case RemoteNamedKey::KpMultiply:
            return XK_KP_Multiply;
        case RemoteNamedKey::KpDivide:
            return XK_KP_Divide;
        case RemoteNamedKey::KpDecimal:
            return XK_KP_Decimal;
        case RemoteNamedKey::F:
            if (key.value >= 1 && key.value <= 35)
            {
                return static_cast<KeySym>(XK_F1 + key.value - 1);
            }
            return 0;
        }
        return 0;
    }

    Display *display_ = nullptr;
#endif

    std::mutex mu_;
    int originX_ = 0;
    int originY_ = 0;
};
