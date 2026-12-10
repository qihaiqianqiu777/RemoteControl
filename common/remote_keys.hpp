#pragma once

#include <cstddef>

// 观看端发来的是 Qt::Key，服务端不链接 Qt。
// 下面的数字和 Qt 6 的 qnamespace.h 一致。
//
// Shift 组合键在 X11 上常常变成“移位后的符号”（例如逗号变成 Key_Less），
// Windows 上则经常仍是原来的键，Shift 另发一个 Key_Shift。
// 所以这里把成对的符号收成同一颗物理键。Shift 本身已经是单独的按下/松开，
// 被控端只要按这颗键，字符由那边当时的 Shift 状态决定，不会再叠一次 Shift。
//
// 小键盘靠修饰位区分，不靠另一个 Qt::Key。0x20000000 就是 Qt::KeypadModifier。
// 协议里 CMD_KEY 的第三个 int32 是 modifiers；老客户端只有两个 int32，当成 0。

namespace RemoteKey
{
constexpr int Space = 0x20;
constexpr int Exclam = 0x21;
constexpr int QuoteDbl = 0x22;
constexpr int NumberSign = 0x23;
constexpr int Dollar = 0x24;
constexpr int Percent = 0x25;
constexpr int Ampersand = 0x26;
constexpr int Apostrophe = 0x27;
constexpr int ParenLeft = 0x28;
constexpr int ParenRight = 0x29;
constexpr int Asterisk = 0x2a;
constexpr int Plus = 0x2b;
constexpr int Comma = 0x2c;
constexpr int Minus = 0x2d;
constexpr int Period = 0x2e;
constexpr int Slash = 0x2f;
constexpr int Colon = 0x3a;
constexpr int Semicolon = 0x3b;
constexpr int Less = 0x3c;
constexpr int Equal = 0x3d;
constexpr int Greater = 0x3e;
constexpr int Question = 0x3f;
constexpr int At = 0x40;
constexpr int BracketLeft = 0x5b;
constexpr int Backslash = 0x5c;
constexpr int BracketRight = 0x5d;
constexpr int AsciiCircum = 0x5e;
constexpr int Underscore = 0x5f;
constexpr int QuoteLeft = 0x60;
constexpr int BraceLeft = 0x7b;
constexpr int Bar = 0x7c;
constexpr int BraceRight = 0x7d;
constexpr int AsciiTilde = 0x7e;

constexpr int Escape = 0x01000000;
constexpr int Tab = 0x01000001;
constexpr int Backtab = 0x01000002;
constexpr int Backspace = 0x01000003;
constexpr int Return = 0x01000004;
constexpr int Enter = 0x01000005;
constexpr int Insert = 0x01000006;
constexpr int Delete = 0x01000007;
constexpr int Pause = 0x01000008;
constexpr int Print = 0x01000009;
constexpr int Home = 0x01000010;
constexpr int End = 0x01000011;
constexpr int Left = 0x01000012;
constexpr int Up = 0x01000013;
constexpr int Right = 0x01000014;
constexpr int Down = 0x01000015;
constexpr int PageUp = 0x01000016;
constexpr int PageDown = 0x01000017;
constexpr int Shift = 0x01000020;
constexpr int Control = 0x01000021;
constexpr int Meta = 0x01000022;
constexpr int Alt = 0x01000023;
constexpr int CapsLock = 0x01000024;
constexpr int NumLock = 0x01000025;
constexpr int ScrollLock = 0x01000026;
constexpr int F1 = 0x01000030;
constexpr int Menu = 0x01000055;
constexpr int KeypadModifier = 0x20000000;
} // namespace RemoteKey

// 被控端真正要按下去的键。字母和数字用 value 里的字符，其余用命名键。
enum class RemoteKeyKind
{
    // 不用 None：X11 的头文件把 None 定义成宏。
    Unmapped,
    Letter,
    Digit,
    Named
};

enum class RemoteNamedKey
{
    Space,
    Escape,
    Tab,
    Backspace,
    Return,
    KpEnter,
    Insert,
    Delete,
    Home,
    End,
    Left,
    Up,
    Right,
    Down,
    PageUp,
    PageDown,
    Shift,
    Control,
    Alt,
    Meta,
    CapsLock,
    NumLock,
    ScrollLock,
    Print,
    Pause,
    Menu,
    F,
    Comma,
    Period,
    Slash,
    Semicolon,
    Apostrophe,
    Minus,
    Equal,
    BracketLeft,
    BracketRight,
    Backslash,
    Grave,
    KpAdd,
    KpSubtract,
    KpMultiply,
    KpDivide,
    KpDecimal
};

struct ResolvedRemoteKey
{
    RemoteKeyKind kind = RemoteKeyKind::Unmapped;
    int value = 0;
    bool numpad = false;
    RemoteNamedKey named = RemoteNamedKey::Space;
};

// modifiers 里只看小键盘这一位。输入法、死键、多媒体键返回 None：
// 协议传的是键码不是已经组好的文字，远程输入法状态对不上。
inline ResolvedRemoteKey resolveRemoteKey(int qtKey, int modifiers)
{
    ResolvedRemoteKey out;
    const bool keypad = (modifiers & RemoteKey::KeypadModifier) != 0;
    out.numpad = keypad;

    if (qtKey >= 'A' && qtKey <= 'Z' && !keypad)
    {
        out.kind = RemoteKeyKind::Letter;
        out.value = qtKey;
        return out;
    }
    if (qtKey >= '0' && qtKey <= '9')
    {
        out.kind = RemoteKeyKind::Digit;
        out.value = qtKey;
        return out;
    }

    if (keypad)
    {
        switch (qtKey)
        {
        case RemoteKey::Asterisk:
            out.kind = RemoteKeyKind::Named;
            out.named = RemoteNamedKey::KpMultiply;
            return out;
        case RemoteKey::Plus:
            out.kind = RemoteKeyKind::Named;
            out.named = RemoteNamedKey::KpAdd;
            return out;
        case RemoteKey::Minus:
            out.kind = RemoteKeyKind::Named;
            out.named = RemoteNamedKey::KpSubtract;
            return out;
        case RemoteKey::Slash:
            out.kind = RemoteKeyKind::Named;
            out.named = RemoteNamedKey::KpDivide;
            return out;
        case RemoteKey::Period:
        case RemoteKey::Comma:
            out.kind = RemoteKeyKind::Named;
            out.named = RemoteNamedKey::KpDecimal;
            return out;
        case RemoteKey::Enter:
            out.kind = RemoteKeyKind::Named;
            out.named = RemoteNamedKey::KpEnter;
            return out;
        default:
            break;
        }
    }

    // 移位符号收成未按 Shift 时的那颗键。Shift 键事件另外发送。
    switch (qtKey)
    {
    case RemoteKey::Exclam:
    case RemoteKey::At:
    case RemoteKey::NumberSign:
    case RemoteKey::Dollar:
    case RemoteKey::Percent:
    case RemoteKey::AsciiCircum:
    case RemoteKey::Ampersand:
    case RemoteKey::Asterisk:
    case RemoteKey::ParenLeft:
    case RemoteKey::ParenRight:
    {
        static const int kShiftedDigit[] = {
            RemoteKey::Exclam, '1', RemoteKey::At, '2', RemoteKey::NumberSign, '3',
            RemoteKey::Dollar, '4', RemoteKey::Percent, '5', RemoteKey::AsciiCircum, '6',
            RemoteKey::Ampersand, '7', RemoteKey::Asterisk, '8', RemoteKey::ParenLeft, '9',
            RemoteKey::ParenRight, '0'};
        for (std::size_t i = 0; i + 1 < sizeof(kShiftedDigit) / sizeof(kShiftedDigit[0]); i += 2)
        {
            if (kShiftedDigit[i] == qtKey)
            {
                out.kind = RemoteKeyKind::Digit;
                out.value = kShiftedDigit[i + 1];
                out.numpad = false;
                return out;
            }
        }
        break;
    }
    case RemoteKey::Less:
        qtKey = RemoteKey::Comma;
        break;
    case RemoteKey::Greater:
        qtKey = RemoteKey::Period;
        break;
    case RemoteKey::Question:
        qtKey = RemoteKey::Slash;
        break;
    case RemoteKey::Colon:
        qtKey = RemoteKey::Semicolon;
        break;
    case RemoteKey::QuoteDbl:
        qtKey = RemoteKey::Apostrophe;
        break;
    case RemoteKey::Underscore:
        qtKey = RemoteKey::Minus;
        break;
    case RemoteKey::Plus:
        qtKey = RemoteKey::Equal;
        break;
    case RemoteKey::BraceLeft:
        qtKey = RemoteKey::BracketLeft;
        break;
    case RemoteKey::BraceRight:
        qtKey = RemoteKey::BracketRight;
        break;
    case RemoteKey::Bar:
        qtKey = RemoteKey::Backslash;
        break;
    case RemoteKey::AsciiTilde:
        qtKey = RemoteKey::QuoteLeft;
        break;
    case RemoteKey::Backtab:
        qtKey = RemoteKey::Tab;
        break;
    default:
        break;
    }

    out.kind = RemoteKeyKind::Named;
    switch (qtKey)
    {
    case RemoteKey::Space:
        out.named = RemoteNamedKey::Space;
        break;
    case RemoteKey::Escape:
        out.named = RemoteNamedKey::Escape;
        break;
    case RemoteKey::Tab:
        out.named = RemoteNamedKey::Tab;
        break;
    case RemoteKey::Backspace:
        out.named = RemoteNamedKey::Backspace;
        break;
    case RemoteKey::Return:
        out.named = RemoteNamedKey::Return;
        break;
    case RemoteKey::Enter:
        out.named = RemoteNamedKey::KpEnter;
        break;
    case RemoteKey::Insert:
        out.named = RemoteNamedKey::Insert;
        break;
    case RemoteKey::Delete:
        out.named = RemoteNamedKey::Delete;
        break;
    case RemoteKey::Home:
        out.named = RemoteNamedKey::Home;
        break;
    case RemoteKey::End:
        out.named = RemoteNamedKey::End;
        break;
    case RemoteKey::Left:
        out.named = RemoteNamedKey::Left;
        break;
    case RemoteKey::Up:
        out.named = RemoteNamedKey::Up;
        break;
    case RemoteKey::Right:
        out.named = RemoteNamedKey::Right;
        break;
    case RemoteKey::Down:
        out.named = RemoteNamedKey::Down;
        break;
    case RemoteKey::PageUp:
        out.named = RemoteNamedKey::PageUp;
        break;
    case RemoteKey::PageDown:
        out.named = RemoteNamedKey::PageDown;
        break;
    case RemoteKey::Shift:
        out.named = RemoteNamedKey::Shift;
        break;
    case RemoteKey::Control:
        out.named = RemoteNamedKey::Control;
        break;
    case RemoteKey::Alt:
        out.named = RemoteNamedKey::Alt;
        break;
    case RemoteKey::Meta:
        out.named = RemoteNamedKey::Meta;
        break;
    case RemoteKey::CapsLock:
        out.named = RemoteNamedKey::CapsLock;
        break;
    case RemoteKey::NumLock:
        out.named = RemoteNamedKey::NumLock;
        break;
    case RemoteKey::ScrollLock:
        out.named = RemoteNamedKey::ScrollLock;
        break;
    case RemoteKey::Print:
        out.named = RemoteNamedKey::Print;
        break;
    case RemoteKey::Pause:
        out.named = RemoteNamedKey::Pause;
        break;
    case RemoteKey::Menu:
        out.named = RemoteNamedKey::Menu;
        break;
    case RemoteKey::Comma:
        out.named = RemoteNamedKey::Comma;
        break;
    case RemoteKey::Period:
        out.named = RemoteNamedKey::Period;
        break;
    case RemoteKey::Slash:
        out.named = RemoteNamedKey::Slash;
        break;
    case RemoteKey::Semicolon:
        out.named = RemoteNamedKey::Semicolon;
        break;
    case RemoteKey::Apostrophe:
        out.named = RemoteNamedKey::Apostrophe;
        break;
    case RemoteKey::Minus:
        out.named = RemoteNamedKey::Minus;
        break;
    case RemoteKey::Equal:
        out.named = RemoteNamedKey::Equal;
        break;
    case RemoteKey::BracketLeft:
        out.named = RemoteNamedKey::BracketLeft;
        break;
    case RemoteKey::BracketRight:
        out.named = RemoteNamedKey::BracketRight;
        break;
    case RemoteKey::Backslash:
        out.named = RemoteNamedKey::Backslash;
        break;
    case RemoteKey::QuoteLeft:
        out.named = RemoteNamedKey::Grave;
        break;
    default:
        if (qtKey >= RemoteKey::F1 && qtKey < RemoteKey::F1 + 24)
        {
            out.named = RemoteNamedKey::F;
            out.value = qtKey - RemoteKey::F1 + 1;
            break;
        }
        out.kind = RemoteKeyKind::Unmapped;
        break;
    }
    return out;
}
