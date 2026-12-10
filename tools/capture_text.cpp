#include "../server/dxgi_capture.hpp"
#include "../common/file_utils.hpp"

// 单独的采集探针：鼠标在哪个屏幕就抓哪个屏幕，存一张 bmp。
// 不参与 RemoteServer / RemoteQtClient。bmp 已被 gitignore。

int main()
{
    DxgiCapture capture;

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

        Sleep(100);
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

    if (!FileUtils::writeBinaryFile("dxgi_monitor.bmp", bmpData))
    {
        Log::error("write bmp failed");
        return 1;
    }

    Log::info("save dxgi_monitor.bmp success");
    return 0;
}
