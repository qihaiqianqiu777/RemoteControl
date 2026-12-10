#pragma once

#include "config.hpp"
#include "protocol.hpp"
#include "socket_utils.hpp"
#include "stream_crypto.hpp"
#include "input_inject.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// 观看端集合：握手、键鼠、以及把同一路码流发给所有还活着的连接。
// 采集线程不在这里。这里只回答“现在有没有人在看”和“把这一包发出去”。

struct Viewer
{
    SOCKET sock = INVALID_SOCKET;
    std::mutex sendMu;
    StreamCipher crypto;
    std::atomic<bool> alive{true};
};


extern InputInjector injector;
extern std::atomic<int> requestedBitrate;
extern std::atomic<bool> needKeyframe;

bool sendRelayHello(SOCKET sock, int role, const std::string &room, const std::string &extra, uint32_t session, bool withSession);
bool publishViewer(const std::shared_ptr<Viewer> &viewer, const AppConfig &config, int captureWidth, int captureHeight, int frameWidth, int frameHeight);
void receiveLoop(const std::shared_ptr<Viewer> &viewer);
void outputSize(int srcWidth, int srcHeight, int maxWidth, int &dstWidth, int &dstHeight);
std::vector<char> streamInfoBody(int captureWidth, int captureHeight, int frameWidth, int frameHeight);
void broadcast(int cmd, const std::vector<char> &body);
bool hasViewers();
