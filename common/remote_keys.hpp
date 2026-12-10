#pragma once

// 这些值和 Qt::Key 相同，客户端可以直接把 QKeyEvent::key() 发出去。
// 服务端不链接 Qt，只认这些数字。
namespace RemoteKey
{
constexpr int Space = 0x20;
constexpr int Escape = 0x01000000;
constexpr int Tab = 0x01000001;
constexpr int Backspace = 0x01000003;
constexpr int Return = 0x01000004;
constexpr int Enter = 0x01000005;
constexpr int Insert = 0x01000006;
constexpr int Delete = 0x01000007;
constexpr int Left = 0x01000012;
constexpr int Up = 0x01000013;
constexpr int Right = 0x01000014;
constexpr int Down = 0x01000015;
constexpr int Shift = 0x01000020;
constexpr int Control = 0x01000021;
constexpr int Meta = 0x01000022;
constexpr int Alt = 0x01000023;
constexpr int F1 = 0x01000030;
} // namespace RemoteKey
