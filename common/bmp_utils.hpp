#pragma once

#include <cstdint>
#include <cstring>
#include <vector>

// 不依赖 Windows.h，方便把 BMP 头和像素布局做成纯逻辑测试。
// 布局和原来的 DxgiCapture::buildBmpData 一致：32 位、自上而下、alpha 填 0xFF。

#pragma pack(push, 1)
struct BmpFileHeader
{
    uint16_t bfType;
    uint32_t bfSize;
    uint16_t bfReserved1;
    uint16_t bfReserved2;
    uint32_t bfOffBits;
};

struct BmpInfoHeader
{
    uint32_t biSize;
    int32_t biWidth;
    int32_t biHeight;
    uint16_t biPlanes;
    uint16_t biBitCount;
    uint32_t biCompression;
    uint32_t biSizeImage;
    int32_t biXPelsPerMeter;
    int32_t biYPelsPerMeter;
    uint32_t biClrUsed;
    uint32_t biClrImportant;
};
#pragma pack(pop)

static_assert(sizeof(BmpFileHeader) == 14, "BITMAPFILEHEADER is 14 bytes");
static_assert(sizeof(BmpInfoHeader) == 40, "BITMAPINFOHEADER is 40 bytes");

inline bool buildBgraBmp(
    int width,
    int height,
    const unsigned char *pixels,
    std::size_t pixelBytes,
    std::vector<char> &bmpData)
{
    bmpData.clear();

    if (width <= 0 || height <= 0 || pixels == nullptr)
    {
        return false;
    }

    const int bytesPerPixel = 4;
    const std::size_t imageSize =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * bytesPerPixel;

    if (pixelBytes < imageSize)
    {
        return false;
    }

    BmpFileHeader fileHeader{};
    BmpInfoHeader infoHeader{};

    fileHeader.bfType = 0x4D42;
    fileHeader.bfOffBits = sizeof(BmpFileHeader) + sizeof(BmpInfoHeader);
    fileHeader.bfSize = fileHeader.bfOffBits + static_cast<uint32_t>(imageSize);

    infoHeader.biSize = sizeof(BmpInfoHeader);
    infoHeader.biWidth = width;
    infoHeader.biHeight = -height;
    infoHeader.biPlanes = 1;
    infoHeader.biBitCount = 32;
    infoHeader.biCompression = 0;
    infoHeader.biSizeImage = static_cast<uint32_t>(imageSize);

    bmpData.resize(fileHeader.bfSize);

    char *dst = bmpData.data();
    std::memcpy(dst, &fileHeader, sizeof(fileHeader));
    dst += sizeof(fileHeader);
    std::memcpy(dst, &infoHeader, sizeof(infoHeader));
    dst += sizeof(infoHeader);
    std::memcpy(dst, pixels, imageSize);

    auto *bmpPixels = reinterpret_cast<unsigned char *>(dst);
    for (std::size_t i = 3; i < imageSize; i += bytesPerPixel)
    {
        bmpPixels[i] = 0xFF;
    }

    return true;
}
