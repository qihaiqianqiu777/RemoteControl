#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// 自定义 TCP 帧。magic 只用来区分“这是不是我们的包”，不是登录凭证。
// 谁能看屏幕由启动时的共享密钥握手决定，见 auth_session.hpp。
// 握手之后的包体用会话密钥加密，见 stream_crypto.hpp。
//
// 字节序沿用最初的实现：按本机小端把结构体原样拷进 TCP。
// Windows 和 Linux 的 x64 都是小端，协议测试也在小端上跑。

#pragma pack(push, 1)
struct PacketHeader
{
    int magic;
    int cmd;
    int body_len;
};
#pragma pack(pop)

static_assert(sizeof(PacketHeader) == 12, "PacketHeader must stay a packed 12-byte header");

// CMD_VIDEO_PACKET 的 body 前面是这个头，后面才是 Annex B 的 H.264。
#pragma pack(push, 1)
struct VideoPacketMeta
{
    int64_t pts;
    int32_t time_base_num;
    int32_t time_base_den;
    int32_t flags;
};
#pragma pack(pop)

static_assert(sizeof(VideoPacketMeta) == 20, "VideoPacketMeta must stay packed");

struct Packet
{
    std::vector<char> body;
    PacketHeader header{};

    const std::string getBodyString() const
    {
        return std::string(body.begin(), body.end());
    }
};

enum Cmd
{
    CMD_AUTH_CHALLENGE = 100, // 服务端 -> 客户端，32 字节随机数
    CMD_AUTH_RESPONSE = 101,  // 客户端 -> 服务端，HMAC-SHA256
    CMD_AUTH_OK = 102,
    CMD_AUTH_FAIL = 103,
    CMD_HEARTBEAT = 110,      // 画面静止时也保持连接，避免收包超时
    CMD_STREAM_INFO = 120,    // 采集分辨率和编码分辨率
    CMD_SET_BITRATE = 130,    // 客户端请求新的码率
    CMD_RELAY_HELLO = 140,     // 连上中继时的第一包，中继自己消费
    CMD_RELAY_ATTACH = 141,    // 中继通知主机：有新的观看端，带会话号
    CMD_RELAY_CANDIDATE = 142, // 中继告诉观看端：可以先试的直连地址
    CMD_RELAY_CANCEL = 143,    // 观看端已经直连成功，取消这一路转发
    CMD_RELAY_PROCEED = 144,   // 观看端直连失败或没有候选，继续走中继转发
    CMD_SCREEN_FRAME = 200,   // 早期 BMP 帧，当前主路径不再发送
    CMD_VIDEO_PACKET = 210,   // VideoPacketMeta + H.264
    CMD_MOUSE_MOVE = 300,     // 采集坐标系里的绝对位置
    CMD_MOUSE_BUTTON = 301,   // 1 左 2 中 3 右，以及按下或松开
    CMD_MOUSE_WHEEL = 302,
    CMD_KEY = 303,            // Qt 键值、按下或松开，可选第三个 int32 是修饰位（小键盘）
    CMD_CLIPBOARD_TEXT = 400, // 双向 UTF-8 文本剪贴板同步
    CMD_FILE_BEGIN = 410,     // uint32 transferId + uint64 totalSize + UTF-8 basename
    CMD_FILE_CHUNK = 411,     // uint32 transferId + 分片数据
    CMD_FILE_END = 412,       // uint32 transferId
    CMD_FILE_ACK = 413,       // uint32 transferId + int32 status (0=ok) + UTF-8 message
    CMD_DISCONNECT = 600
};

enum class FrameStatus
{
    Ok,
    NeedMore,
    BadMagic,
    BadLength
};

class Protocol
{
public:
    static constexpr int MAGIC = 0x55AA77CC;
    static constexpr int kMaxBodyLen = 40 * 1024 * 1024;
    static constexpr std::size_t kMaxClipboardBytes = 256 * 1024;
    static constexpr std::size_t kFileChunkBytes = 64 * 1024;
    static constexpr int32_t kVideoFlagKeyframe = 1;
    static constexpr std::size_t kAuthTokenLen = 32;

    static std::vector<char> makePacket(int cmd, const std::vector<char> &body)
    {
        std::vector<char> packet(sizeof(PacketHeader) + body.size());

        PacketHeader *header = reinterpret_cast<PacketHeader *>(packet.data());
        header->magic = MAGIC;
        header->cmd = cmd;
        header->body_len = static_cast<int>(body.size());

        if (!body.empty())
        {
            std::memcpy(packet.data() + sizeof(PacketHeader), body.data(), body.size());
        }
        return packet;
    }

    static std::vector<char> makeVideoBody(
        int64_t pts,
        int32_t timeBaseNum,
        int32_t timeBaseDen,
        int32_t flags,
        const char *h264,
        std::size_t h264Len)
    {
        VideoPacketMeta meta{};
        meta.pts = pts;
        meta.time_base_num = timeBaseNum;
        meta.time_base_den = timeBaseDen;
        meta.flags = flags;

        std::vector<char> body(sizeof(meta) + h264Len);
        std::memcpy(body.data(), &meta, sizeof(meta));
        if (h264 != nullptr && h264Len > 0)
        {
            std::memcpy(body.data() + sizeof(meta), h264, h264Len);
        }
        return body;
    }

    static bool parseVideoBody(
        const std::vector<char> &body,
        VideoPacketMeta &meta,
        const char *&h264,
        std::size_t &h264Len)
    {
        if (body.size() < sizeof(VideoPacketMeta))
        {
            return false;
        }

        std::memcpy(&meta, body.data(), sizeof(meta));
        if (meta.time_base_num <= 0 || meta.time_base_den <= 0)
        {
            return false;
        }

        h264 = body.data() + sizeof(VideoPacketMeta);
        h264Len = body.size() - sizeof(VideoPacketMeta);
        return true;
    }

    static std::vector<char> makeFileBeginBody(uint32_t transferId, uint64_t totalSize, const std::string &fileName)
    {
        std::vector<char> body(sizeof(uint32_t) + sizeof(uint64_t) + fileName.size());
        std::memcpy(body.data(), &transferId, sizeof(uint32_t));
        std::memcpy(body.data() + sizeof(uint32_t), &totalSize, sizeof(uint64_t));
        if (!fileName.empty())
        {
            std::memcpy(body.data() + sizeof(uint32_t) + sizeof(uint64_t), fileName.data(), fileName.size());
        }
        return body;
    }

    static bool parseFileBeginBody(const std::vector<char> &body, uint32_t &transferId, uint64_t &totalSize, std::string &fileName)
    {
        constexpr std::size_t kHeaderSize = sizeof(uint32_t) + sizeof(uint64_t);
        if (body.size() <= kHeaderSize)
        {
            return false;
        }
        std::memcpy(&transferId, body.data(), sizeof(uint32_t));
        std::memcpy(&totalSize, body.data() + sizeof(uint32_t), sizeof(uint64_t));
        fileName.assign(body.data() + kHeaderSize, body.size() - kHeaderSize);
        return !fileName.empty();
    }

    static std::vector<char> makeFileChunkBody(uint32_t transferId, const char *data, std::size_t len)
    {
        std::vector<char> body(sizeof(uint32_t) + len);
        std::memcpy(body.data(), &transferId, sizeof(uint32_t));
        if (data != nullptr && len > 0)
        {
            std::memcpy(body.data() + sizeof(uint32_t), data, len);
        }
        return body;
    }

    static bool parseFileChunkBody(const std::vector<char> &body, uint32_t &transferId, const char *&data, std::size_t &len)
    {
        if (body.size() < sizeof(uint32_t))
        {
            return false;
        }
        std::memcpy(&transferId, body.data(), sizeof(uint32_t));
        data = body.data() + sizeof(uint32_t);
        len = body.size() - sizeof(uint32_t);
        return true;
    }

    static std::vector<char> makeFileEndBody(uint32_t transferId)
    {
        std::vector<char> body(sizeof(uint32_t));
        std::memcpy(body.data(), &transferId, sizeof(uint32_t));
        return body;
    }

    static bool parseFileEndBody(const std::vector<char> &body, uint32_t &transferId)
    {
        if (body.size() < sizeof(uint32_t))
        {
            return false;
        }
        std::memcpy(&transferId, body.data(), sizeof(uint32_t));
        return true;
    }

    static std::vector<char> makeFileAckBody(uint32_t transferId, int32_t status, const std::string &message)
    {
        std::vector<char> body(sizeof(uint32_t) + sizeof(int32_t) + message.size());
        std::memcpy(body.data(), &transferId, sizeof(uint32_t));
        std::memcpy(body.data() + sizeof(uint32_t), &status, sizeof(int32_t));
        if (!message.empty())
        {
            std::memcpy(body.data() + sizeof(uint32_t) + sizeof(int32_t), message.data(), message.size());
        }
        return body;
    }

    static bool parseFileAckBody(const std::vector<char> &body, uint32_t &transferId, int32_t &status, std::string &message)
    {
        constexpr std::size_t kHeaderSize = sizeof(uint32_t) + sizeof(int32_t);
        if (body.size() < kHeaderSize)
        {
            return false;
        }
        std::memcpy(&transferId, body.data(), sizeof(uint32_t));
        std::memcpy(&status, body.data() + sizeof(uint32_t), sizeof(int32_t));
        message.assign(body.data() + kHeaderSize, body.size() - kHeaderSize);
        return true;
    }

    // 从一段字节里取出完整的一帧。
    // TCP 会把两帧粘在一次 recv 里，也会把一帧拆开，所以 consumed 只前进完整帧的长度。
    static FrameStatus tryConsume(const char *data, std::size_t size, std::size_t &consumed, Packet &packet)
    {
        consumed = 0;
        if (size < sizeof(PacketHeader))
        {
            return FrameStatus::NeedMore;
        }

        PacketHeader header{};
        std::memcpy(&header, data, sizeof(header));

        if (header.magic != MAGIC)
        {
            return FrameStatus::BadMagic;
        }
        if (header.body_len < 0 || header.body_len > kMaxBodyLen)
        {
            return FrameStatus::BadLength;
        }

        const std::size_t total = sizeof(PacketHeader) + static_cast<std::size_t>(header.body_len);
        if (size < total)
        {
            return FrameStatus::NeedMore;
        }

        packet.header = header;
        packet.body.assign(data + sizeof(PacketHeader), data + total);
        consumed = total;
        return FrameStatus::Ok;
    }
};
