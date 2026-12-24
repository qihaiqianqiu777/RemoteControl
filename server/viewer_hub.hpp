#pragma once

#include "clipboard_sync.hpp"
#include "config.hpp"
#include "file_transfer.hpp"
#include "input_inject.hpp"
#include "protocol.hpp"
#include "socket_utils.hpp"
#include "stream_crypto.hpp"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

// 观看端集合：握手、键鼠（含断线防卡键）、剪贴板、文件接收，以及同一路码流的异步分发。

struct OutboundPacket
{
    int cmd = 0;
    std::shared_ptr<const std::vector<char>> body;
    bool isVideo = false;
    bool isKeyframe = false;
};

struct BroadcastStats
{
    int activeViewers = 0;
    int congestedViewers = 0;
    int droppedViewers = 0;
    std::size_t maxQueueDepth = 0;
};

struct Viewer
{
    SOCKET sock = INVALID_SOCKET;
    StreamCipher crypto;
    std::atomic<bool> alive{true};

    // 每观看端独立发送队列（不与 viewersMu 嵌套加锁）
    std::mutex queueMu;
    std::condition_variable queueCv;
    std::deque<OutboundPacket> sendQueue;
    std::size_t queuedBytes = 0;
    bool awaitingKeyframe = true;
    int consecutiveDrops = 0;
    std::thread sendThread;

    // 追踪当前观看端按下的键鼠，异常断线时自动释放避免卡键
    std::mutex inputMu;
    std::set<int32_t> pressedKeys;
    std::set<int32_t> pressedButtons;
};

extern InputInjector injector;
extern ServerClipboard serverClipboard;
extern ServerFileReceiver fileReceiver;
extern std::atomic<int> requestedBitrate;
extern std::atomic<bool> needKeyframe;

bool sendRelayHello(SOCKET sock, int role, const std::string &room, const std::string &extra, uint32_t session, bool withSession);
bool publishViewer(const std::shared_ptr<Viewer> &viewer, const AppConfig &config, int captureWidth, int captureHeight, int frameWidth, int frameHeight);
void receiveLoop(const std::shared_ptr<Viewer> &viewer);
void outputSize(int srcWidth, int srcHeight, int maxWidth, int &dstWidth, int &dstHeight);
std::vector<char> streamInfoBody(int captureWidth, int captureHeight, int frameWidth, int frameHeight);
void sendToSingleViewer(const std::shared_ptr<Viewer> &viewer, int cmd, const std::vector<char> &body);
void broadcast(int cmd, const std::vector<char> &body);
BroadcastStats broadcastVideo(const std::vector<char> &body, bool keyframe);
bool hasViewers();
int viewerCount();
