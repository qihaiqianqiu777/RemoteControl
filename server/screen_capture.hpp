#pragma once

#include "capture_types.hpp"

// 服务端只依赖这层名字。Windows 仍是 DXGI，Linux 是 X11。
#if defined(_WIN32)
#include "dxgi_capture.hpp"
using ScreenCapture = DxgiCapture;
#else
#include "x11_capture.hpp"
using ScreenCapture = X11Capture;
#endif
