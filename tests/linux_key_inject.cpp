// 在本机 X11 上造一个窗口，把标点和小键盘注入进去，读回 KeyPress。
// 不连远程桌面，只验证 InputInjector 选中的键码。

#include "input_inject.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <chrono>
#include <cstring>
#include <iostream>
#include <thread>

namespace
{

int g_failed = 0;

void expect(bool ok, const char *text)
{
    if (!ok)
    {
        std::cerr << "FAIL " << text << std::endl;
        ++g_failed;
    }
}

bool waitKey(Display *display, Window window, KeySym *sym, char *text, std::size_t textSize, unsigned int *keycode)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (std::chrono::steady_clock::now() < deadline)
    {
        while (XPending(display) > 0)
        {
            XEvent event;
            XNextEvent(display, &event);
            if (event.type != KeyPress || event.xkey.window != window)
            {
                continue;
            }
            const KeySym seen = XLookupKeysym(&event.xkey, 0);
            if (seen == XK_Shift_L || seen == XK_Shift_R || seen == XK_Control_L || seen == XK_Alt_L)
            {
                continue;
            }
            *sym = seen;
            if (keycode != nullptr)
            {
                *keycode = event.xkey.keycode;
            }
            text[0] = '\0';
            XLookupString(&event.xkey, text, static_cast<int>(textSize - 1), nullptr, nullptr);
            text[textSize - 1] = '\0';
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

} // namespace

int main()
{
    Display *display = XOpenDisplay(nullptr);
    if (display == nullptr)
    {
        std::cerr << "no DISPLAY\n";
        return 1;
    }
    const int screen = DefaultScreen(display);
    Window window = XCreateSimpleWindow(
        display, RootWindow(display, screen), 40, 40, 200, 80, 0, 0, BlackPixel(display, screen));
    XSelectInput(display, window, KeyPressMask | FocusChangeMask);
    XMapWindow(display, window);
    XFlush(display);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    XSetInputFocus(display, window, RevertToParent, CurrentTime);
    XFlush(display);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    InputInjector injector;
    if (!injector.init())
    {
        std::cerr << "injector init failed\n";
        return 1;
    }

    auto press = [&](int key, int modifiers, KeySym *sym, char *text, unsigned int *keycode) {
        injector.key(key, true, modifiers);
        injector.key(key, false, modifiers);
        return waitKey(display, window, sym, text, 16, keycode);
    };

    KeySym sym = 0;
    char text[16];
    expect(press(RemoteKey::Comma, 0, &sym, text, nullptr) && text[0] == ',', "comma inject");
    expect(press(RemoteKey::Period, 0, &sym, text, nullptr) && text[0] == '.', "period inject");
    expect(press(RemoteKey::Minus, 0, &sym, text, nullptr) && text[0] == '-', "minus inject");
    expect(press(RemoteKey::Slash, 0, &sym, text, nullptr) && text[0] == '/', "slash inject");
    expect(press(RemoteKey::Semicolon, 0, &sym, text, nullptr) && text[0] == ';', "semicolon inject");
    expect(press(RemoteKey::Equal, 0, &sym, text, nullptr) && text[0] == '=', "equal inject");
    expect(press(RemoteKey::QuoteLeft, 0, &sym, text, nullptr) && text[0] == '`', "grave inject");

    injector.key(RemoteKey::Shift, true, 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    expect(press(RemoteKey::Less, 0, &sym, text, nullptr) && text[0] == '<', "shifted comma via Key_Less");
    injector.key(RemoteKey::Shift, false, 0);
    while (XPending(display) > 0)
    {
        XEvent event;
        XNextEvent(display, &event);
    }

    expect(press(RemoteKey::Home, 0, &sym, text, nullptr) && sym == XK_Home, "home keysym");
    expect(press(RemoteKey::PageDown, 0, &sym, text, nullptr) && sym == XK_Page_Down, "page down keysym");

    unsigned int code = 0;
    const KeyCode keypad5 = XKeysymToKeycode(display, XK_KP_5);
    const bool gotKp = press('5', RemoteKey::KeypadModifier, &sym, text, &code);
    expect(gotKp && keypad5 != 0 && code == keypad5, "keypad 5 keycode");

    injector.shutdown();
    XDestroyWindow(display, window);
    XCloseDisplay(display);
    if (g_failed != 0)
    {
        std::cerr << g_failed << " inject check(s) failed\n";
        return 1;
    }
    std::cout << "key inject checks passed\n";
    return 0;
}
