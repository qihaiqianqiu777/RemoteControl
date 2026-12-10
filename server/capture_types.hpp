#pragma once

#include <vector>

// Windows DXGI 和 Linux X11 共用的采集结果。
// Timeout：这一小段时间没有新画面。X11 每次都能读到当前像素，通常不会走这条。
enum class CaptureStatus
{
    Frame,
    Timeout,
    Error
};

// 几乎全黑的帧不编码。阈值和原来的 DXGI 路径一样：整帧 RGB 总和小于 1000。
inline bool frameIsBlack(const std::vector<unsigned char> &pixels)
{
    if (pixels.empty())
    {
        return true;
    }

    long long sum = 0;
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
    {
        sum += pixels[i];
        sum += pixels[i + 1];
        sum += pixels[i + 2];
    }
    return sum < 1000;
}
