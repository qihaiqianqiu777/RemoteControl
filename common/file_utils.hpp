#pragma once
#include "log.hpp"

#include <vector>
#include <fstream>
#include <iostream>

class FileUtils
{
public:
    static bool readBinaryFile(const char *filename, std::vector<char> &data)
    {
        data.clear();

        std::ifstream file(filename, std::ios::binary);
        if (!file)
        {
            Log::error(std::string("open file failed: ") + filename);
            return false;
        }
        // 移动到文件末尾，获取文件大小
        file.seekg(0, std::ios::end);
        std::streamsize size = file.tellg();

        file.seekg(0, std::ios::beg);

        if (size <= 0)
        {
            Log::error(std::string("file empty: ") + filename);
            return false;
        }

        data.resize(static_cast<size_t>(size));

        // 读取文件
        if (!file.read(data.data(), size))
        {
            Log::error(std::string("read file failed: ") + filename);
            return false;
        }
        return true;
    }

    // vector<char>转为二进制文件
    static bool writeBinaryFile(const char *filename, const std::vector<char> &data)
    {
        std::ofstream file(filename, std::ios::binary);

        if (!file)
        {
            Log::error(std::string("creat file failed: ") + filename);
            return false;
        }

        if (!data.empty())
        {
            file.write(data.data(), static_cast<std::streamsize>(data.size()));
        }
        return true;
    }
};