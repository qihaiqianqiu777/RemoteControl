#pragma once

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

// 轻量局域网 HTTP/1.1 手机互传服务（零第三方依赖）。
// 手机免装 App，扫码即可双向传输文件（流式读写，支持大文件不爆内存）和文本/剪贴板。
class MobileDropServer
{
public:
    struct SharedFile
    {
        uint32_t id = 0;
        std::string name;
        std::string fullPath;
        uint64_t size = 0;
    };

    using FileReceivedCallback = std::function<void(const std::string &savedPath, const std::string &fileName, uint64_t bytes)>;
    using TextReceivedCallback = std::function<void(const std::string &utf8Text)>;
    using ClipboardProvider = std::function<std::string()>;

    MobileDropServer() = default;
    ~MobileDropServer()
    {
        stop();
    }

    MobileDropServer(const MobileDropServer &) = delete;
    MobileDropServer &operator=(const MobileDropServer &) = delete;

    static std::vector<std::string> enumerateLanIPv4s()
    {
        std::vector<std::string> preferred;
        std::vector<std::string> others;

        auto classify = [&](const std::string &ip) {
            if (ip.empty() || ip.rfind("127.", 0) == 0 || ip.rfind("169.254.", 0) == 0 || ip == "0.0.0.0")
            {
                return;
            }
            if (std::find(preferred.begin(), preferred.end(), ip) != preferred.end() ||
                std::find(others.begin(), others.end(), ip) != others.end())
            {
                return;
            }
            if (ip.rfind("192.168.", 0) == 0 || ip.rfind("10.", 0) == 0 || ip.rfind("172.", 0) == 0)
            {
                preferred.push_back(ip);
            }
            else
            {
                others.push_back(ip);
            }
        };

#if defined(_WIN32)
        char hostName[256] = {};
        if (gethostname(hostName, sizeof(hostName) - 1) == 0)
        {
            addrinfo hints{};
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;
            addrinfo *res = nullptr;
            if (getaddrinfo(hostName, nullptr, &hints, &res) == 0 && res != nullptr)
            {
                for (addrinfo *p = res; p != nullptr; p = p->ai_next)
                {
                    auto *sa = reinterpret_cast<sockaddr_in *>(p->ai_addr);
                    char buf[INET_ADDRSTRLEN] = {};
                    if (inet_ntop(AF_INET, &sa->sin_addr, buf, sizeof(buf)) != nullptr)
                    {
                        classify(buf);
                    }
                }
                freeaddrinfo(res);
            }
        }
#else
        ifaddrs *ifaddr = nullptr;
        if (getifaddrs(&ifaddr) == 0 && ifaddr != nullptr)
        {
            for (ifaddrs *ifa = ifaddr; ifa != nullptr; ifa = ifa->ifa_next)
            {
                if (ifa->ifa_addr == nullptr || ifa->ifa_addr->sa_family != AF_INET)
                {
                    continue;
                }
                auto *sa = reinterpret_cast<sockaddr_in *>(ifa->ifa_addr);
                char buf[INET_ADDRSTRLEN] = {};
                if (inet_ntop(AF_INET, &sa->sin_addr, buf, sizeof(buf)) != nullptr)
                {
                    classify(buf);
                }
            }
            freeifaddrs(ifaddr);
        }
#endif
        preferred.insert(preferred.end(), others.begin(), others.end());
        if (preferred.empty())
        {
            preferred.push_back("127.0.0.1");
        }
        return preferred;
    }

    void setReceiveDir(const std::string &dir)
    {
        std::lock_guard<std::mutex> lock(stateMu);
        receiveDir = dir.empty() ? "RemoteControl_Received" : dir;
    }

    std::string getReceiveDir() const
    {
        std::lock_guard<std::mutex> lock(stateMu);
        return receiveDir;
    }

    void setCallbacks(FileReceivedCallback onFile, TextReceivedCallback onText, ClipboardProvider getClipboard)
    {
        std::lock_guard<std::mutex> lock(stateMu);
        fileCb = std::move(onFile);
        textCb = std::move(onText);
        clipboardProvider = std::move(getClipboard);
    }

    uint32_t addSharedFile(const std::string &localPath)
    {
        std::error_code ec;
        const std::filesystem::path p = std::filesystem::u8path(localPath);
        if (!std::filesystem::is_regular_file(p, ec))
        {
            return 0;
        }
        SharedFile sf;
        sf.name = p.filename().u8string();
        sf.fullPath = localPath;
        sf.size = std::filesystem::file_size(p, ec);

        std::lock_guard<std::mutex> lock(stateMu);
        for (const auto &existing : sharedFiles)
        {
            if (existing.fullPath == localPath)
            {
                return existing.id;
            }
        }
        sf.id = nextFileId++;
        sharedFiles.push_back(sf);
        return sf.id;
    }

    void removeSharedFile(uint32_t id)
    {
        std::lock_guard<std::mutex> lock(stateMu);
        sharedFiles.erase(
            std::remove_if(sharedFiles.begin(), sharedFiles.end(), [id](const SharedFile &f) { return f.id == id; }),
            sharedFiles.end());
    }

    std::vector<SharedFile> listSharedFiles() const
    {
        std::lock_guard<std::mutex> lock(stateMu);
        return sharedFiles;
    }

    bool start(uint16_t preferredPort = 9010)
    {
        stop();

        token = generateToken();
        listenSock = createListenSocket(preferredPort, boundPort);
        if (listenSock == kInvalidSock)
        {
            // 若首选端口被占用，回退到系统自动分配端口
            listenSock = createListenSocket(0, boundPort);
        }
        if (listenSock == kInvalidSock)
        {
            return false;
        }

        running = true;
        acceptThread = std::thread(&MobileDropServer::acceptLoop, this);
        return true;
    }

    void stop()
    {
        running = false;
        if (listenSock != kInvalidSock)
        {
            closeRawSocket(listenSock);
            listenSock = kInvalidSock;
        }
        if (acceptThread.joinable())
        {
            acceptThread.join();
        }
        boundPort = 0;
    }

    bool isRunning() const { return running.load(); }
    uint16_t port() const { return boundPort; }
    std::string accessToken() const { return token; }

    std::string urlForHost(const std::string &hostIp) const
    {
        if (!running.load() || boundPort == 0)
        {
            return {};
        }
        return "http://" + hostIp + ":" + std::to_string(boundPort) + "/?t=" + token;
    }

private:
#if defined(_WIN32)
    using RawSocket = SOCKET;
    static constexpr RawSocket kInvalidSock = INVALID_SOCKET;
#else
    using RawSocket = int;
    static constexpr RawSocket kInvalidSock = -1;
#endif

    static void closeRawSocket(RawSocket s)
    {
        if (s == kInvalidSock)
        {
            return;
        }
#if defined(_WIN32)
        closesocket(s);
#else
        close(s);
#endif
    }

    static RawSocket createListenSocket(uint16_t port, uint16_t &outPort)
    {
        RawSocket s = ::socket(AF_INET, SOCK_STREAM, 0);
        if (s == kInvalidSock)
        {
            return kInvalidSock;
        }
        int opt = 1;
        ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&opt), sizeof(opt));

        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(port);

        if (::bind(s, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0 ||
            ::listen(s, 16) != 0)
        {
            closeRawSocket(s);
            return kInvalidSock;
        }

        sockaddr_in actual{};
#if defined(_WIN32)
        int len = sizeof(actual);
#else
        socklen_t len = sizeof(actual);
#endif
        if (::getsockname(s, reinterpret_cast<sockaddr *>(&actual), &len) == 0)
        {
            outPort = ntohs(actual.sin_port);
        }
        else
        {
            outPort = port;
        }
        return s;
    }

    static std::string generateToken()
    {
        std::random_device rd;
        std::mt19937_64 gen((static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd()));
        std::ostringstream oss;
        oss << std::hex << std::setfill('0') << std::setw(16) << gen();
        return oss.str();
    }

    static std::string urlDecode(const std::string &in)
    {
        std::string out;
        out.reserve(in.size());
        for (std::size_t i = 0; i < in.size(); ++i)
        {
            if (in[i] == '%' && i + 2 < in.size() &&
                std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
                std::isxdigit(static_cast<unsigned char>(in[i + 2])))
            {
                const int hi = std::isdigit(static_cast<unsigned char>(in[i + 1]))
                                   ? (in[i + 1] - '0')
                                   : (std::tolower(static_cast<unsigned char>(in[i + 1])) - 'a' + 10);
                const int lo = std::isdigit(static_cast<unsigned char>(in[i + 2]))
                                   ? (in[i + 2] - '0')
                                   : (std::tolower(static_cast<unsigned char>(in[i + 2])) - 'a' + 10);
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
            }
            else if (in[i] == '+')
            {
                out.push_back(' ');
            }
            else
            {
                out.push_back(in[i]);
            }
        }
        return out;
    }

    static std::string urlEncode(const std::string &in)
    {
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(in.size() * 3);
        for (unsigned char c : in)
        {
            if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
            {
                out.push_back(static_cast<char>(c));
            }
            else
            {
                out.push_back('%');
                out.push_back(kHex[c >> 4]);
                out.push_back(kHex[c & 0x0F]);
            }
        }
        return out;
    }

    static std::string jsonEscape(const std::string &in)
    {
        std::string out;
        out.reserve(in.size() + 8);
        for (unsigned char c : in)
        {
            switch (c)
            {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    out += ' ';
                }
                else
                {
                    out.push_back(static_cast<char>(c));
                }
                break;
            }
        }
        return out;
    }

    static std::string sanitizeFilename(const std::string &raw)
    {
        std::string name = raw;
        const std::size_t slash = name.find_last_of("/\\");
        if (slash != std::string::npos)
        {
            name = name.substr(slash + 1);
        }
        for (char &ch : name)
        {
            if (ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|' ||
                static_cast<unsigned char>(ch) < 32)
            {
                ch = '_';
            }
        }
        if (name.empty() || name == "." || name == "..")
        {
            name = "mobile_file.bin";
        }
        return name;
    }

    static std::string getQueryParam(const std::string &query, const std::string &key)
    {
        std::size_t pos = 0;
        while (pos < query.size())
        {
            const std::size_t amp = query.find('&', pos);
            const std::string pair = query.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
            const std::size_t eq = pair.find('=');
            if (eq != std::string::npos && pair.substr(0, eq) == key)
            {
                return urlDecode(pair.substr(eq + 1));
            }
            if (amp == std::string::npos)
            {
                break;
            }
            pos = amp + 1;
        }
        return {};
    }

    static bool sendAllRaw(RawSocket s, const void *data, std::size_t len)
    {
        const char *p = static_cast<const char *>(data);
        std::size_t sent = 0;
        while (sent < len)
        {
#if defined(_WIN32)
            const int flags = 0;
#else
            const int flags = MSG_NOSIGNAL;
#endif
            const int chunk = static_cast<int>(std::min<std::size_t>(len - sent, 64 * 1024));
            const int n = ::send(s, p + sent, chunk, flags);
            if (n <= 0)
            {
                return false;
            }
            sent += static_cast<std::size_t>(n);
        }
        return true;
    }

    static void sendResponse(RawSocket s, int code, const std::string &status, const std::string &contentType,
                             const std::string &body)
    {
        std::ostringstream oss;
        oss << "HTTP/1.1 " << code << " " << status << "\r\n"
            << "Content-Type: " << contentType << "\r\n"
            << "Content-Length: " << body.size() << "\r\n"
            << "Cache-Control: no-store\r\n"
            << "Connection: close\r\n\r\n";
        const std::string hdr = oss.str();
        sendAllRaw(s, hdr.data(), hdr.size());
        if (!body.empty())
        {
            sendAllRaw(s, body.data(), body.size());
        }
    }

    void acceptLoop()
    {
        while (running.load())
        {
#if defined(_WIN32)
            WSAPOLLFD pfd{};
            pfd.fd = listenSock;
            pfd.events = POLLRDNORM;
            const int ready = WSAPoll(&pfd, 1, 150);
#else
            pollfd pfd{};
            pfd.fd = listenSock;
            pfd.events = POLLIN;
            const int ready = poll(&pfd, 1, 150);
#endif
            if (ready <= 0)
            {
                continue;
            }
            RawSocket client = ::accept(listenSock, nullptr, nullptr);
            if (client == kInvalidSock)
            {
                continue;
            }
            std::thread(&MobileDropServer::handleClient, this, client).detach();
        }
    }

    void handleClient(RawSocket client)
    {
        // 设置读写超时，防止异常连接长期挂死
#if defined(_WIN32)
        DWORD timeoutMs = 15000;
        ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeoutMs), sizeof(timeoutMs));
        ::setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&timeoutMs), sizeof(timeoutMs));
#else
        timeval tv{};
        tv.tv_sec = 15;
        tv.tv_usec = 0;
        ::setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif

        // 1. 读取 HTTP 请求头（最多 32 KB）
        std::string buffer;
        buffer.reserve(4096);
        std::size_t headerEnd = std::string::npos;
        char temp[4096];
        while (headerEnd == std::string::npos && buffer.size() < 32 * 1024)
        {
            const int n = ::recv(client, temp, sizeof(temp), 0);
            if (n <= 0)
            {
                closeRawSocket(client);
                return;
            }
            buffer.append(temp, static_cast<std::size_t>(n));
            headerEnd = buffer.find("\r\n\r\n");
        }
        if (headerEnd == std::string::npos)
        {
            sendResponse(client, 400, "Bad Request", "text/plain; charset=utf-8", "Invalid HTTP header");
            closeRawSocket(client);
            return;
        }

        const std::string headerPart = buffer.substr(0, headerEnd);
        const std::string leftoverBody = buffer.substr(headerEnd + 4);

        // 2. 解析请求行与 Content-Length
        std::istringstream hss(headerPart);
        std::string method, target, version;
        hss >> method >> target >> version;

        uint64_t contentLength = 0;
        std::string headerToken;
        std::string line;
        std::getline(hss, line);
        while (std::getline(hss, line))
        {
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            const std::size_t colon = line.find(':');
            if (colon == std::string::npos)
            {
                continue;
            }
            std::string key = line.substr(0, colon);
            std::string val = line.substr(colon + 1);
            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            while (!val.empty() && (val.front() == ' ' || val.front() == '\t'))
            {
                val.erase(val.begin());
            }
            if (key == "content-length")
            {
                contentLength = std::strtoull(val.c_str(), nullptr, 10);
            }
            else if (key == "x-token")
            {
                headerToken = val;
            }
        }

        std::string path = target;
        std::string query;
        const std::size_t qpos = target.find('?');
        if (qpos != std::string::npos)
        {
            path = target.substr(0, qpos);
            query = target.substr(qpos + 1);
        }

        const std::string reqToken = !headerToken.empty() ? headerToken : getQueryParam(query, "t");
        if (reqToken != token)
        {
            sendResponse(client, 403, "Forbidden", "text/plain; charset=utf-8", "访问令牌无效，请重新扫描电脑端二维码。");
            closeRawSocket(client);
            return;
        }

        // 3. 路由分发
        if (method == "GET" && (path == "/" || path == "/index.html"))
        {
            sendResponse(client, 200, "OK", "text/html; charset=utf-8", mobileWebHtml());
        }
        else if (method == "GET" && path == "/api/files")
        {
            const auto files = listSharedFiles();
            std::ostringstream json;
            json << "[";
            for (std::size_t i = 0; i < files.size(); ++i)
            {
                if (i > 0) json << ",";
                json << "{\"id\":" << files[i].id
                     << ",\"name\":\"" << jsonEscape(files[i].name)
                     << "\",\"size\":" << files[i].size << "}";
            }
            json << "]";
            sendResponse(client, 200, "OK", "application/json; charset=utf-8", json.str());
        }
        else if (method == "GET" && path == "/api/download")
        {
            const uint32_t id = static_cast<uint32_t>(std::strtoul(getQueryParam(query, "id").c_str(), nullptr, 10));
            SharedFile targetFile;
            bool found = false;
            {
                std::lock_guard<std::mutex> lock(stateMu);
                for (const auto &f : sharedFiles)
                {
                    if (f.id == id)
                    {
                        targetFile = f;
                        found = true;
                        break;
                    }
                }
            }
            if (!found)
            {
                sendResponse(client, 404, "Not Found", "text/plain; charset=utf-8", "File not found");
            }
            else
            {
                streamFileToClient(client, targetFile);
            }
        }
        else if (method == "POST" && path == "/api/upload")
        {
            handleUpload(client, query, contentLength, leftoverBody);
        }
        else if (method == "GET" && path == "/api/text")
        {
            ClipboardProvider provider;
            {
                std::lock_guard<std::mutex> lock(stateMu);
                provider = clipboardProvider;
            }
            const std::string text = provider ? provider() : std::string{};
            sendResponse(client, 200, "OK", "text/plain; charset=utf-8", text);
        }
        else if (method == "POST" && path == "/api/text")
        {
            constexpr uint64_t kMaxText = 256 * 1024;
            if (contentLength > kMaxText)
            {
                sendResponse(client, 413, "Payload Too Large", "text/plain; charset=utf-8", "文本超过 256 KB 上限");
            }
            else
            {
                std::string body = leftoverBody;
                if (body.size() > contentLength)
                {
                    body.resize(static_cast<std::size_t>(contentLength));
                }
                while (body.size() < contentLength)
                {
                    const int want = static_cast<int>(std::min<uint64_t>(contentLength - body.size(), sizeof(temp)));
                    const int n = ::recv(client, temp, want, 0);
                    if (n <= 0)
                    {
                        break;
                    }
                    body.append(temp, static_cast<std::size_t>(n));
                }
                TextReceivedCallback cb;
                {
                    std::lock_guard<std::mutex> lock(stateMu);
                    cb = textCb;
                }
                if (cb && !body.empty())
                {
                    cb(body);
                }
                sendResponse(client, 200, "OK", "application/json; charset=utf-8", "{\"ok\":true}");
            }
        }
        else
        {
            sendResponse(client, 404, "Not Found", "text/plain; charset=utf-8", "Not Found");
        }

        closeRawSocket(client);
    }

    void streamFileToClient(RawSocket client, const SharedFile &file)
    {
        std::ifstream ifs(std::filesystem::u8path(file.fullPath), std::ios::binary);
        if (!ifs)
        {
            sendResponse(client, 404, "Not Found", "text/plain; charset=utf-8", "Cannot open file");
            return;
        }
        std::error_code ec;
        const uint64_t size = std::filesystem::file_size(std::filesystem::u8path(file.fullPath), ec);

        std::ostringstream oss;
        oss << "HTTP/1.1 200 OK\r\n"
            << "Content-Type: application/octet-stream\r\n"
            << "Content-Length: " << size << "\r\n"
            << "Content-Disposition: attachment; filename*=UTF-8''" << urlEncode(file.name) << "\r\n"
            << "Connection: close\r\n\r\n";
        const std::string hdr = oss.str();
        if (!sendAllRaw(client, hdr.data(), hdr.size()))
        {
            return;
        }

        char buf[64 * 1024];
        while (ifs)
        {
            ifs.read(buf, sizeof(buf));
            const std::streamsize got = ifs.gcount();
            if (got <= 0)
            {
                break;
            }
            if (!sendAllRaw(client, buf, static_cast<std::size_t>(got)))
            {
                return;
            }
        }
    }

    void handleUpload(RawSocket client, const std::string &query, uint64_t contentLength, const std::string &leftover)
    {
        constexpr uint64_t kMaxUploadBytes = 4ULL * 1024ULL * 1024ULL * 1024ULL; // 4 GB
        if (contentLength > kMaxUploadBytes)
        {
            sendResponse(client, 413, "Payload Too Large", "text/plain; charset=utf-8", "文件超过 4 GB 上限");
            return;
        }

        const std::string cleanName = sanitizeFilename(getQueryParam(query, "name"));
        std::string dir;
        FileReceivedCallback cb;
        {
            std::lock_guard<std::mutex> lock(stateMu);
            dir = receiveDir;
            cb = fileCb;
        }

        std::error_code ec;
        const std::filesystem::path dirPath = std::filesystem::u8path(dir);
        std::filesystem::create_directories(dirPath, ec);
        if (ec)
        {
            sendResponse(client, 500, "Internal Server Error", "text/plain; charset=utf-8", "无法创建接收目录");
            return;
        }

        std::filesystem::path targetPath = dirPath / std::filesystem::u8path(cleanName);
        if (std::filesystem::exists(targetPath, ec))
        {
            const std::string stem = targetPath.stem().u8string();
            const std::string ext = targetPath.extension().u8string();
            for (int i = 1; i <= 9999; ++i)
            {
                const std::filesystem::path cand = dirPath / std::filesystem::u8path(stem + " (" + std::to_string(i) + ")" + ext);
                if (!std::filesystem::exists(cand, ec))
                {
                    targetPath = cand;
                    break;
                }
            }
        }

        std::ofstream ofs(targetPath, std::ios::binary | std::ios::trunc);
        if (!ofs)
        {
            sendResponse(client, 500, "Internal Server Error", "text/plain; charset=utf-8", "无法写入目标文件");
            return;
        }

        uint64_t written = 0;
        if (!leftover.empty())
        {
            const std::size_t take = static_cast<std::size_t>(std::min<uint64_t>(leftover.size(), contentLength));
            ofs.write(leftover.data(), static_cast<std::streamsize>(take));
            written += take;
        }

        char buf[64 * 1024];
        while (written < contentLength && running.load())
        {
            const int want = static_cast<int>(std::min<uint64_t>(contentLength - written, sizeof(buf)));
            const int n = ::recv(client, buf, want, 0);
            if (n <= 0)
            {
                break;
            }
            ofs.write(buf, n);
            if (!ofs)
            {
                break;
            }
            written += static_cast<uint64_t>(n);
        }
        ofs.close();

        if (written != contentLength)
        {
            std::filesystem::remove(targetPath, ec);
            sendResponse(client, 400, "Bad Request", "text/plain; charset=utf-8", "上传中断或文件不完整");
            return;
        }

        const std::string savedPath = targetPath.u8string();
        const std::string savedName = targetPath.filename().u8string();
        if (cb)
        {
            cb(savedPath, savedName, written);
        }

        sendResponse(client, 200, "OK", "application/json; charset=utf-8",
                     "{\"ok\":true,\"name\":\"" + jsonEscape(savedName) + "\"}");
    }

    static std::string mobileWebHtml()
    {
        return R"HTML(<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1">
<title>RemoteControl 手机互传</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{font-family:-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif;background:#0f141e;color:#f1f5f9;padding:16px;min-height:100vh}
.wrap{max-width:520px;margin:0 auto;display:flex;flex-direction:column;gap:14px}
.head{display:flex;align-items:center;justify-content:space-between;padding:4px 2px}
.title{font-size:20px;font-weight:700}
.badge{font-size:12px;color:#34d399;background:rgba(16,185,129,.14);border:1px solid rgba(16,185,129,.35);padding:4px 10px;border-radius:999px}
.card{background:#181f2c;border:1px solid #2d384d;border-radius:16px;padding:16px}
.card h2{font-size:15px;font-weight:700;margin-bottom:10px;color:#e2e8f0}
.btn{width:100%;border:none;border-radius:12px;padding:13px 16px;font-size:15px;font-weight:600;cursor:pointer;color:#fff;background:#3b82f6}
.btn:active{opacity:.85}
.btn-sub{background:#253147;color:#dbeafe;border:1px solid #354463}
.row{display:flex;gap:8px;margin-top:8px}
textarea{width:100%;min-height:76px;background:#101622;color:#f8fafc;border:1px solid #2d384d;border-radius:12px;padding:10px 12px;font-size:14px;resize:vertical}
.prog-wrap{margin-top:10px;display:none}
.prog-bar{height:8px;background:#101622;border-radius:999px;overflow:hidden;border:1px solid #2d384d}
.prog-fill{height:100%;width:0;background:linear-gradient(90deg,#3b82f6,#38bdf8);transition:width .1s}
.status{margin-top:8px;font-size:13px;color:#94a3b8;word-break:break-all}
.file-list{display:flex;flex-direction:column;gap:8px}
.file-item{display:flex;align-items:center;justify-content:space-between;gap:10px;background:#101622;border:1px solid #263147;border-radius:12px;padding:10px 12px}
.file-meta{min-width:0}
.file-name{font-size:14px;font-weight:600;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.file-size{font-size:12px;color:#94a3b8;margin-top:2px}
.dl{flex-shrink:0;text-decoration:none;background:#3b82f6;color:#fff;padding:7px 14px;border-radius:10px;font-size:13px;font-weight:600}
.empty{font-size:13px;color:#64748b;text-align:center;padding:12px 0}
</style>
</head>
<body>
<div class="wrap">
  <div class="head">
    <div class="title">RemoteControl 互传</div>
    <div class="badge">局域网直连</div>
  </div>

  <div class="card">
    <h2>发送照片 / 视频 / 文件到电脑</h2>
    <input id="picker" type="file" multiple style="display:none">
    <button class="btn" onclick="document.getElementById('picker').click()">选择文件上传</button>
    <div id="progWrap" class="prog-wrap">
      <div class="prog-bar"><div id="progFill" class="prog-fill"></div></div>
    </div>
    <div id="uploadStatus" class="status">支持多选原图与大文件，直接保存到电脑接收目录。</div>
  </div>

  <div class="card">
    <h2>文本 / 剪贴板速传</h2>
    <textarea id="textInput" placeholder="输入或粘贴文字、验证码、链接，一键发到电脑剪贴板..."></textarea>
    <div class="row">
      <button class="btn" onclick="sendText()">发到电脑剪贴板</button>
      <button class="btn btn-sub" onclick="fetchText()">拉取电脑剪贴板</button>
    </div>
    <div id="textStatus" class="status"></div>
  </div>

  <div class="card">
    <div style="display:flex;align-items:center;justify-content:space-between;margin-bottom:10px">
      <h2 style="margin:0">从电脑下载文件</h2>
      <button class="btn btn-sub" style="width:auto;padding:5px 12px;font-size:12px" onclick="loadFiles()">刷新</button>
    </div>
    <div id="fileList" class="file-list"><div class="empty">加载中...</div></div>
  </div>
</div>
<script>
const token = new URLSearchParams(location.search).get('t') || '';
function fmtSize(b){
  if(b<1024) return b+' B';
  if(b<1048576) return (b/1024).toFixed(1)+' KB';
  if(b<1073741824) return (b/1048576).toFixed(2)+' MB';
  return (b/1073741824).toFixed(2)+' GB';
}
document.getElementById('picker').addEventListener('change', async (e) => {
  const files = Array.from(e.target.files || []);
  if(!files.length) return;
  const wrap = document.getElementById('progWrap');
  const fill = document.getElementById('progFill');
  const st = document.getElementById('uploadStatus');
  wrap.style.display = 'block';
  let ok = 0;
  for(let i=0;i<files.length;i++){
    const f = files[i];
    st.textContent = `正在上传 (${i+1}/${files.length}): ${f.name} (${fmtSize(f.size)})`;
    fill.style.width = '0%';
    const success = await new Promise((resolve) => {
      const xhr = new XMLHttpRequest();
      xhr.open('POST', `/api/upload?t=${encodeURIComponent(token)}&name=${encodeURIComponent(f.name)}`);
      xhr.upload.onprogress = (ev) => {
        if(ev.lengthComputable) fill.style.width = Math.round(ev.loaded*100/ev.total) + '%';
      };
      xhr.onload = () => resolve(xhr.status === 200);
      xhr.onerror = () => resolve(false);
      xhr.send(f);
    });
    if(success) ok++;
  }
  fill.style.width = '100%';
  st.textContent = `完成：成功上传 ${ok}/${files.length} 个文件到电脑。`;
  e.target.value = '';
});
async function sendText(){
  const txt = document.getElementById('textInput').value;
  const st = document.getElementById('textStatus');
  if(!txt){ st.textContent = '请先输入文本'; return; }
  const r = await fetch(`/api/text?t=${encodeURIComponent(token)}`, {method:'POST', body:txt});
  st.textContent = r.ok ? '已发送到电脑剪贴板' : '发送失败';
}
async function fetchText(){
  const st = document.getElementById('textStatus');
  const r = await fetch(`/api/text?t=${encodeURIComponent(token)}`);
  if(!r.ok){ st.textContent = '拉取失败'; return; }
  const txt = await r.text();
  document.getElementById('textInput').value = txt;
  st.textContent = txt ? '已拉取电脑剪贴板内容' : '电脑剪贴板为空';
}
async function loadFiles(){
  const box = document.getElementById('fileList');
  try{
    const r = await fetch(`/api/files?t=${encodeURIComponent(token)}`);
    const arr = await r.json();
    if(!arr.length){ box.innerHTML = '<div class="empty">电脑端暂未添加分享文件</div>'; return; }
    box.innerHTML = '';
    arr.forEach(f => {
      const item = document.createElement('div');
      item.className = 'file-item';
      item.innerHTML = `<div class="file-meta"><div class="file-name"></div><div class="file-size">${fmtSize(f.size)}</div></div><a class="dl" href="/api/download?t=${encodeURIComponent(token)}&id=${f.id}">下载</a>`;
      item.querySelector('.file-name').textContent = f.name;
      box.appendChild(item);
    });
  }catch(err){
    box.innerHTML = '<div class="empty">连接已断开，请重新扫码</div>';
  }
}
loadFiles();
</script>
</body>
</html>)HTML";
    }

    mutable std::mutex stateMu;
    std::string receiveDir = "RemoteControl_Received";
    std::vector<SharedFile> sharedFiles;
    uint32_t nextFileId = 1;
    FileReceivedCallback fileCb;
    TextReceivedCallback textCb;
    ClipboardProvider clipboardProvider;

    std::atomic<bool> running{false};
    RawSocket listenSock = kInvalidSock;
    uint16_t boundPort = 0;
    std::string token;
    std::thread acceptThread;
};
