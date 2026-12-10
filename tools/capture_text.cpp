#include "../server/screen_capture.hpp"
#include "../common/file_utils.hpp"

#include <chrono>
#include <thread>

// 单独的采集探针：鼠标在哪个屏幕就抓哪个屏幕，存一张 bmp。
// Windows 走 DXGI，Linux 走 X11。不参与正常的远程桌面传输。bmp 已被 gitignore。

int main()
{
    ScreenCapture capture;

    if (!capture.initByCursorMonitor())
    {
        Log::error("initByCursorMonitor failed");
        return 1;
    }

    std::vector<unsigned char> pixels;
    bool gotFrame = false;

    for (int i = 0; i < 50; i++)
    {
        const CaptureStatus status = capture.captureFrame(pixels);
        if (status == CaptureStatus::Frame && !capture.isBlackFrame(pixels))
        {
            gotFrame = true;
            break;
        }

        if (status == CaptureStatus::Frame)
        {
            Log::info("frame is black, retry...");
        }
        else
        {
            Log::info("no valid frame, retry...");
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    if (!gotFrame)
    {
        Log::error("failed to capture visible frame");
        return 1;
    }

    if (pixels.empty())
    {
        Log::error("pixels empty");
        return 1;
    }

    std::vector<char> bmpData;
    if (!capture.buildBmpData(pixels, bmpData))
    {
        Log::error("buildBmpData failed");
        return 1;
    }

    if (!FileUtils::writeBinaryFile("capture.bmp", bmpData))
    {
        Log::error("write bmp failed");
        return 1;
    }

    Log::info("save capture.bmp success");
    return 0;
}
