#pragma once

#include <cstddef>

// recv()/read() 不保证一次拿到完整数据，也不保证一次只拿到一帧。
// 这里循环读取，直到 len 个字节全部到齐，或者对端关闭 / 超时 / 出错。

enum class IoStatus
{
    Ok,
    Closed,
    Timeout,
    Error
};

template <typename ReadFn>
IoStatus readExact(ReadFn readSome, char *buffer, int len)
{
    if (len < 0)
    {
        return IoStatus::Error;
    }

    int received = 0;
    while (received < len)
    {
        int n = 0;
        const IoStatus status = readSome(buffer + received, len - received, n);
        if (status != IoStatus::Ok)
        {
            return status;
        }
        if (n <= 0)
        {
            return IoStatus::Error;
        }
        received += n;
    }
    return IoStatus::Ok;
}
