#pragma once

#include "bmp_utils.hpp"
#include "capture_types.hpp"
#include "log.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xfixes.h>

#include <sys/ipc.h>
#include <sys/shm.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// Linux 桌面采集。用 X11 根窗口上鼠标所在的 RandR 输出。
// XFixes 光标像素是预乘的 ARGB，画进画面时按热点对齐。
// 优先 MIT-SHM，失败再退回 XGetImage。
//
// 输出和 Windows 路径一样是紧凑 BGRA，alpha 填 255。
// X 的 32 位像素经常把最高字节留空，不填的话 Qt 会把它当成全透明。

class X11Capture
{
public:
    X11Capture() = default;

    ~X11Capture()
    {
        cleanup();
    }

    X11Capture(const X11Capture &) = delete;
    X11Capture &operator=(const X11Capture &) = delete;

    bool initByCursorMonitor()
    {
        cleanup();

        display = XOpenDisplay(nullptr);
        if (display == nullptr)
        {
            const char *wayland = std::getenv("WAYLAND_DISPLAY");
            if (wayland != nullptr && wayland[0] != '\0')
            {
                Log::error("XOpenDisplay failed. WAYLAND_DISPLAY is set, but capture is X11 only. Pure Wayland needs XWayland or is not supported.");
            }
            else
            {
                Log::error("XOpenDisplay failed. Set DISPLAY to an X11 server.");
            }
            return false;
        }

        XSetErrorHandler(xErrorHandler);
        screen = DefaultScreen(display);
        root = RootWindow(display, screen);

        int originX = 0;
        int originY = 0;
        int captureWidth = DisplayWidth(display, screen);
        int captureHeight = DisplayHeight(display, screen);

        if (!outputUnderCursor(originX, originY, captureWidth, captureHeight))
        {
            Log::info("cursor output not found, capturing the default X11 screen");
        }

        // x264 的 YUV420 要偶数宽高。
        captureWidth &= ~1;
        captureHeight &= ~1;
        if (captureWidth <= 0 || captureHeight <= 0)
        {
            Log::error("X11 capture size is empty");
            cleanup();
            return false;
        }

        originX_ = originX;
        originY_ = originY;
        width = captureWidth;
        height = captureHeight;

        if (!createShmImage())
        {
            Log::info("MIT-SHM unavailable, using XGetImage");
        }

        Log::info("X11 capture " + std::to_string(width) + "x" + std::to_string(height) +
                  " at " + std::to_string(originX_) + "," + std::to_string(originY_));
        return true;
    }

    CaptureStatus captureFrame(std::vector<unsigned char> &pixels)
    {
        pixels.clear();
        if (display == nullptr || width <= 0 || height <= 0)
        {
            Log::error("X11 capture is not initialized");
            return CaptureStatus::Error;
        }

        XImage *frame = nullptr;
        bool owned = false;
        if (useShm && shmImage != nullptr)
        {
            if (!XShmGetImage(display, root, shmImage, originX_, originY_, AllPlanes))
            {
                Log::error("XShmGetImage failed");
                return CaptureStatus::Error;
            }
            frame = shmImage;
        }
        else
        {
            frame = XGetImage(display, root, originX_, originY_, static_cast<unsigned int>(width), static_cast<unsigned int>(height), AllPlanes, ZPixmap);
            if (frame == nullptr)
            {
                Log::error("XGetImage failed");
                return CaptureStatus::Error;
            }
            owned = true;
        }

        const bool converted = convertToBgra(frame, pixels);
        if (owned)
        {
            XDestroyImage(frame);
        }
        if (converted)
        {
            // XShmGetImage 不含光标。XFixes 拿到的是预乘 ARGB，画进送出的 BGRA。
            drawCursor(pixels);
        }
        return converted ? CaptureStatus::Frame : CaptureStatus::Error;
    }

    bool isBlackFrame(const std::vector<unsigned char> &pixels) const
    {
        return frameIsBlack(pixels);
    }

    bool buildBmpData(const std::vector<unsigned char> &pixels, std::vector<char> &bmpData) const
    {
        if (!buildBgraBmp(width, height, pixels.data(), pixels.size(), bmpData))
        {
            Log::error("buildBmpData failed");
            return false;
        }
        return true;
    }

    int getWidth() const
    {
        return width;
    }

    int getHeight() const
    {
        return height;
    }

    int getOriginX() const
    {
        return originX_;
    }

    int getOriginY() const
    {
        return originY_;
    }

    void cleanup()
    {
        if (display != nullptr && useShm && shmInfo != nullptr)
        {
            XShmDetach(display, shmInfo);
        }

        if (shmImage != nullptr)
        {
            if (shmInfo != nullptr && shmInfo->shmaddr != nullptr && shmInfo->shmaddr != reinterpret_cast<char *>(-1))
            {
                shmdt(shmInfo->shmaddr);
            }
            // data 是共享内存，不能交给 XDestroyImage 去 XFree。
            // obdata 指向 shmInfo，XDestroyImage 会把它释放掉。
            shmImage->data = nullptr;
            XDestroyImage(shmImage);
            shmImage = nullptr;
            shmInfo = nullptr;
        }
        else if (shmInfo != nullptr)
        {
            std::free(shmInfo);
            shmInfo = nullptr;
        }

        if (display != nullptr)
        {
            XCloseDisplay(display);
            display = nullptr;
        }

        useShm = false;
        root = 0;
        screen = 0;
        originX_ = 0;
        originY_ = 0;
        width = 0;
        height = 0;
    }

private:
    static int xErrorHandler(Display *, XErrorEvent *event)
    {
        xErrorSeen = true;
        if (event != nullptr)
        {
            Log::error("X11 error code " + std::to_string(event->error_code));
        }
        return 0;
    }

    bool outputUnderCursor(int &originX, int &originY, int &captureWidth, int &captureHeight)
    {
        int eventBase = 0;
        int errorBase = 0;
        if (!XRRQueryExtension(display, &eventBase, &errorBase))
        {
            return false;
        }

        Window rootReturn = 0;
        Window childReturn = 0;
        int rootX = 0;
        int rootY = 0;
        int winX = 0;
        int winY = 0;
        unsigned int mask = 0;
        if (!XQueryPointer(display, root, &rootReturn, &childReturn, &rootX, &rootY, &winX, &winY, &mask))
        {
            return false;
        }

        XRRScreenResources *resources = XRRGetScreenResourcesCurrent(display, root);
        if (resources == nullptr)
        {
            return false;
        }

        bool found = false;
        for (int i = 0; i < resources->noutput; ++i)
        {
            XRROutputInfo *output = XRRGetOutputInfo(display, resources, resources->outputs[i]);
            if (output == nullptr)
            {
                continue;
            }
            if (output->crtc == 0)
            {
                XRRFreeOutputInfo(output);
                continue;
            }

            XRRCrtcInfo *crtc = XRRGetCrtcInfo(display, resources, output->crtc);
            if (crtc != nullptr)
            {
                const int right = crtc->x + static_cast<int>(crtc->width);
                const int bottom = crtc->y + static_cast<int>(crtc->height);
                if (rootX >= crtc->x && rootX < right && rootY >= crtc->y && rootY < bottom && crtc->width > 1 && crtc->height > 1)
                {
                    originX = crtc->x;
                    originY = crtc->y;
                    captureWidth = static_cast<int>(crtc->width);
                    captureHeight = static_cast<int>(crtc->height);
                    found = true;
                }
                XRRFreeCrtcInfo(crtc);
            }
            XRRFreeOutputInfo(output);
            if (found)
            {
                break;
            }
        }

        XRRFreeScreenResources(resources);
        return found;
    }

    bool createShmImage()
    {
        if (!XShmQueryExtension(display))
        {
            return false;
        }

        Visual *visual = DefaultVisual(display, screen);
        const int depth = DefaultDepth(display, screen);
        shmInfo = static_cast<XShmSegmentInfo *>(std::calloc(1, sizeof(XShmSegmentInfo)));
        if (shmInfo == nullptr)
        {
            return false;
        }
        shmImage = XShmCreateImage(display, visual, static_cast<unsigned int>(depth), ZPixmap, nullptr, shmInfo, static_cast<unsigned int>(width), static_cast<unsigned int>(height));
        if (shmImage == nullptr)
        {
            std::free(shmInfo);
            shmInfo = nullptr;
            return false;
        }

        const std::size_t imageBytes = static_cast<std::size_t>(shmImage->bytes_per_line) * static_cast<std::size_t>(shmImage->height);
        shmInfo->shmid = shmget(IPC_PRIVATE, imageBytes, IPC_CREAT | 0600);
        if (shmInfo->shmid < 0)
        {
            destroyShmImageWithoutDetach();
            return false;
        }

        shmInfo->shmaddr = static_cast<char *>(shmat(shmInfo->shmid, nullptr, 0));
        shmInfo->readOnly = False;
        if (shmInfo->shmaddr == reinterpret_cast<char *>(-1))
        {
            shmctl(shmInfo->shmid, IPC_RMID, nullptr);
            destroyShmImageWithoutDetach();
            return false;
        }

        shmImage->data = shmInfo->shmaddr;
        xErrorSeen = false;
        const Bool attached = XShmAttach(display, shmInfo);
        XSync(display, False);
        if (!attached || xErrorSeen)
        {
            shmdt(shmInfo->shmaddr);
            shmctl(shmInfo->shmid, IPC_RMID, nullptr);
            destroyShmImageWithoutDetach();
            return false;
        }

        shmctl(shmInfo->shmid, IPC_RMID, nullptr);
        useShm = true;
        return true;
    }

    void destroyShmImageWithoutDetach()
    {
        if (shmImage != nullptr)
        {
            shmImage->data = nullptr;
            shmImage->obdata = nullptr;
            XDestroyImage(shmImage);
            shmImage = nullptr;
        }
        std::free(shmInfo);
        shmInfo = nullptr;
        useShm = false;
    }

    void drawCursor(std::vector<unsigned char> &pixels)
    {
        int eventBase = 0;
        int errorBase = 0;
        if (display == nullptr || !XFixesQueryExtension(display, &eventBase, &errorBase))
        {
            return;
        }

        XFixesCursorImage *cursor = XFixesGetCursorImage(display);
        if (cursor == nullptr || cursor->pixels == nullptr || cursor->width == 0 || cursor->height == 0)
        {
            if (cursor != nullptr)
            {
                XFree(cursor);
            }
            return;
        }

        // x,y 是热点在根窗口上的位置。图案左上角要再减去热点。
        const int left = static_cast<int>(cursor->x) - static_cast<int>(cursor->xhot) - originX_;
        const int top = static_cast<int>(cursor->y) - static_cast<int>(cursor->yhot) - originY_;
        const int cursorWidth = static_cast<int>(cursor->width);
        const int cursorHeight = static_cast<int>(cursor->height);

        for (int y = 0; y < cursorHeight; ++y)
        {
            const int dstY = top + y;
            if (dstY < 0 || dstY >= height)
            {
                continue;
            }
            for (int x = 0; x < cursorWidth; ++x)
            {
                const int dstX = left + x;
                if (dstX < 0 || dstX >= width)
                {
                    continue;
                }

                // 64 位上 unsigned long 是 8 字节，颜色在低 32 位，格式是预乘 ARGB。
                const unsigned long pixel = cursor->pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(cursorWidth) + static_cast<std::size_t>(x)];
                const unsigned char alpha = static_cast<unsigned char>((pixel >> 24) & 0xFF);
                if (alpha == 0)
                {
                    continue;
                }
                const unsigned char red = static_cast<unsigned char>((pixel >> 16) & 0xFF);
                const unsigned char green = static_cast<unsigned char>((pixel >> 8) & 0xFF);
                const unsigned char blue = static_cast<unsigned char>(pixel & 0xFF);

                unsigned char *dst = pixels.data() + (static_cast<std::size_t>(dstY) * static_cast<std::size_t>(width) + static_cast<std::size_t>(dstX)) * 4;
                if (alpha == 255)
                {
                    dst[0] = blue;
                    dst[1] = green;
                    dst[2] = red;
                    dst[3] = 255;
                }
                else
                {
                    const float inverse = (255.0f - static_cast<float>(alpha)) / 255.0f;
                    dst[0] = static_cast<unsigned char>(blue + dst[0] * inverse);
                    dst[1] = static_cast<unsigned char>(green + dst[1] * inverse);
                    dst[2] = static_cast<unsigned char>(red + dst[2] * inverse);
                    dst[3] = 255;
                }
            }
        }

        XFree(cursor);
    }

    static int maskShift(unsigned long mask)
    {
        int shift = 0;
        if (mask == 0)
        {
            return 0;
        }
        while ((mask & 1UL) == 0)
        {
            mask >>= 1;
            ++shift;
        }
        return shift;
    }

    bool convertToBgra(XImage *frame, std::vector<unsigned char> &pixels) const
    {
        if (frame == nullptr || frame->data == nullptr || frame->width <= 0 || frame->height <= 0)
        {
            return false;
        }

        const int frameWidth = frame->width;
        const int frameHeight = frame->height;
        pixels.assign(static_cast<std::size_t>(frameWidth) * static_cast<std::size_t>(frameHeight) * 4, 0);

        const unsigned long redMask = frame->red_mask;
        const unsigned long greenMask = frame->green_mask;
        const unsigned long blueMask = frame->blue_mask;
        const bool tightBgra = frame->bits_per_pixel == 32 &&
                               frame->byte_order == LSBFirst &&
                               blueMask == 0x000000ffUL &&
                               greenMask == 0x0000ff00UL &&
                               redMask == 0x00ff0000UL;

        if (tightBgra)
        {
            for (int y = 0; y < frameHeight; ++y)
            {
                const auto *src = reinterpret_cast<const unsigned char *>(frame->data) + static_cast<std::size_t>(y) * static_cast<std::size_t>(frame->bytes_per_line);
                unsigned char *dst = pixels.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(frameWidth) * 4;
                for (int x = 0; x < frameWidth; ++x)
                {
                    dst[x * 4] = src[x * 4];
                    dst[x * 4 + 1] = src[x * 4 + 1];
                    dst[x * 4 + 2] = src[x * 4 + 2];
                    dst[x * 4 + 3] = 255;
                }
            }
            return true;
        }

        const int redShift = maskShift(redMask);
        const int greenShift = maskShift(greenMask);
        const int blueShift = maskShift(blueMask);
        const int bytesPerPixel = frame->bits_per_pixel / 8;
        if (bytesPerPixel <= 0)
        {
            return false;
        }

        for (int y = 0; y < frameHeight; ++y)
        {
            const auto *row = reinterpret_cast<const unsigned char *>(frame->data) + static_cast<std::size_t>(y) * static_cast<std::size_t>(frame->bytes_per_line);
            for (int x = 0; x < frameWidth; ++x)
            {
                unsigned long pixel = 0;
                std::memcpy(&pixel, row + static_cast<std::size_t>(x) * static_cast<std::size_t>(bytesPerPixel), static_cast<std::size_t>(bytesPerPixel));
                unsigned char *dst = pixels.data() + (static_cast<std::size_t>(y) * static_cast<std::size_t>(frameWidth) + static_cast<std::size_t>(x)) * 4;
                dst[0] = static_cast<unsigned char>((pixel & blueMask) >> blueShift);
                dst[1] = static_cast<unsigned char>((pixel & greenMask) >> greenShift);
                dst[2] = static_cast<unsigned char>((pixel & redMask) >> redShift);
                dst[3] = 255;
            }
        }
        return true;
    }

    Display *display = nullptr;
    int screen = 0;
    Window root = 0;
    int originX_ = 0;
    int originY_ = 0;
    int width = 0;
    int height = 0;

    bool useShm = false;
    XImage *shmImage = nullptr;
    XShmSegmentInfo *shmInfo = nullptr;

    inline static bool xErrorSeen = false;
};
