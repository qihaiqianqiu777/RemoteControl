#pragma once

#include "log.hpp"

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// 运行参数。优先级：命令行 > config.ini > 默认值。
// 默认地址是 127.0.0.1，不再把局域网 IP 写进源码。
struct AppConfig
{
    std::string host = "127.0.0.1";
    unsigned short port = 9999;
    std::string secret;
    int fps = 10;
    int bitrate = 3000000;
    int recvTimeoutMs = 5000;
    int maxWidth = 0;
    bool hwEncode = true;
    bool enableTray = true;
    std::string receiveDir = "RemoteControl_Received";
    std::string relayHost;
    unsigned short relayPort = 0;
    std::string room;
    bool advertiseDirect = true;
    bool useTls = false;
    std::string tlsCert;
    std::string tlsKey;
    std::string tlsCa;
    std::string stunHost = "stun.l.google.com";
    unsigned short stunPort = 19302;
    std::string logLevel = "info";
    std::string logFile = "remote_control.log";
    bool showHelp = false;
    std::string error;

    static constexpr int kMinSecretLength = 8;

    bool hasSecret() const
    {
        return static_cast<int>(secret.size()) >= kMinSecretLength;
    }

    static std::string helpText()
    {
        return
            "用法:\n"
            "  RemoteServer.exe    [--config 文件] [--port N] [--secret 密钥]\n"
            "                      [--fps N] [--bitrate N] [--max-width N] [--timeout 毫秒]\n"
            "                      [--no-hw-encode] [--no-tray] [--receive-dir 目录]\n"
            "                      [--relay 主机:端口 --room 房间] [--no-advertise]\n"
            "                      [--tls --tls-cert 证书 --tls-key 私钥]\n"
            "                      [--stun 主机:端口]\n"
            "                      [--log-level debug|info|warn|error] [--log-file 路径]\n"
            "  RemoteQtClient.exe  [--config 文件] [--host IP或主机名] [--port N] [--secret 密钥]\n"
            "                      [--relay 主机:端口 --room 房间]\n"
            "                      [--tls --tls-ca 证书]\n"
            "                      [--timeout 毫秒] [--log-level ...] [--log-file 路径]\n"
            "  RemoteRelay.exe     [--port N]\n"
            "\n"
            "默认 host=127.0.0.1 port=9999 fps=10 bitrate=3000000 timeout=5000。\n"
            "服务端默认自动探测硬件编码器（NVENC/QSV/AMF/VAAPI）并在不可用时回退 libx264，可用 --no-hw-encode 强制软编。\n"
            "Windows 服务端默认启用系统托盘（支持开机自启与隐藏控制台），可用 --no-tray 关闭。\n"
            "接收文件默认保存在 RemoteControl_Received/ 目录，可用 --receive-dir 自定义。";
    }

    static std::string missingSecretText()
    {
        return "需要至少 8 个字符的共享密钥。在 config.ini 里写 secret=...，或启动时加 --secret。\n"
               "服务端和客户端必须使用同一个密钥。";
    }

    static void applyIniText(AppConfig &cfg, const std::string &text)
    {
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            trim(line);
            if (line.empty() || line[0] == '#' || line[0] == ';')
            {
                continue;
            }
            const auto pos = line.find('=');
            if (pos == std::string::npos)
            {
                continue;
            }
            std::string key = line.substr(0, pos);
            std::string value = line.substr(pos + 1);
            trim(key);
            trim(value);
            applyKey(cfg, key, value);
        }
    }

    static AppConfig load(int argc, char **argv)
    {
        AppConfig cfg;
        std::string configPath = "config.ini";
        bool configPathExplicit = false;

        std::vector<std::string> args;
        for (int i = 1; i < argc; ++i)
        {
            args.emplace_back(argv[i] == nullptr ? "" : argv[i]);
        }

        for (std::size_t i = 0; i < args.size(); ++i)
        {
            std::string key;
            std::string value;
            if (!splitArg(args, i, key, value))
            {
                cfg.error = "无法识别的参数: " + args[i];
                return cfg;
            }
            if (key == "help" || key == "h")
            {
                cfg.showHelp = true;
                return cfg;
            }
            if (key == "config")
            {
                configPath = value;
                configPathExplicit = true;
            }
        }

        if (cfg.error.empty())
        {
            std::ifstream file(configPath);
            if (file)
            {
                std::stringstream buffer;
                buffer << file.rdbuf();
                applyIniText(cfg, buffer.str());
            }
            else if (configPathExplicit)
            {
                cfg.error = "打不开配置文件: " + configPath;
                return cfg;
            }
        }

        for (std::size_t i = 0; i < args.size(); ++i)
        {
            std::string key;
            std::string value;
            if (!splitArg(args, i, key, value))
            {
                cfg.error = "无法识别的参数: " + args[i];
                return cfg;
            }
            if (key == "help" || key == "h")
            {
                cfg.showHelp = true;
                continue;
            }
            if (key == "config")
            {
                continue;
            }
            if (!applyKey(cfg, key, value))
            {
                cfg.error = "无法识别的参数: --" + key;
                return cfg;
            }
        }

        if (!cfg.error.empty())
        {
            return cfg;
        }
        if (cfg.port == 0)
        {
            cfg.error = "端口必须在 1 到 65535 之间";
        }
        return cfg;
    }

private:
    static void trim(std::string &text)
    {
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
        {
            text.erase(text.begin());
        }
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
        {
            text.pop_back();
        }
        if (text.size() >= 3 &&
            static_cast<unsigned char>(text[0]) == 0xEF &&
            static_cast<unsigned char>(text[1]) == 0xBB &&
            static_cast<unsigned char>(text[2]) == 0xBF)
        {
            text.erase(0, 3);
        }
    }

    static bool splitArg(const std::vector<std::string> &args, std::size_t &index, std::string &key, std::string &value)
    {
        const std::string &token = args[index];
        if (token == "--help" || token == "-h")
        {
            key = "help";
            value.clear();
            return true;
        }
        if (token.size() < 3 || token[0] != '-' || token[1] != '-')
        {
            return false;
        }

        const auto eq = token.find('=');
        if (eq != std::string::npos)
        {
            key = token.substr(2, eq - 2);
            value = token.substr(eq + 1);
            return !key.empty();
        }

        key = token.substr(2);
        if (key == "help" || key == "h" || key == "no-advertise" || key == "tls" ||
            key == "no-hw-encode" || key == "no-tray")
        {
            value.clear();
            return true;
        }
        if (index + 1 >= args.size())
        {
            return false;
        }
        value = args[++index];
        return true;
    }

    static bool parseInt(const std::string &text, int &out)
    {
        if (text.empty())
        {
            return false;
        }
        char *end = nullptr;
        const long value = std::strtol(text.c_str(), &end, 10);
        if (end == text.c_str() || *end != '\0')
        {
            return false;
        }
        out = static_cast<int>(value);
        return true;
    }

    static bool applyKey(AppConfig &cfg, const std::string &key, const std::string &value)
    {
        if (key == "host" || key == "ip")
        {
            if (value.empty())
            {
                cfg.error = "host 不能为空";
                return true;
            }
            cfg.host = value;
            return true;
        }
        if (key == "port")
        {
            int parsed = 0;
            if (!parseInt(value, parsed) || parsed <= 0 || parsed > 65535)
            {
                cfg.error = "端口必须在 1 到 65535 之间";
                return true;
            }
            cfg.port = static_cast<unsigned short>(parsed);
            return true;
        }
        if (key == "secret")
        {
            cfg.secret = value;
            return true;
        }
        if (key == "fps")
        {
            int parsed = 0;
            if (!parseInt(value, parsed) || parsed < 1 || parsed > 60)
            {
                cfg.error = "fps 必须在 1 到 60 之间";
                return true;
            }
            cfg.fps = parsed;
            return true;
        }
        if (key == "bitrate")
        {
            int parsed = 0;
            if (!parseInt(value, parsed) || parsed < 100000 || parsed > 50000000)
            {
                cfg.error = "bitrate 必须在 100000 到 50000000 之间";
                return true;
            }
            cfg.bitrate = parsed;
            return true;
        }
        if (key == "timeout" || key == "recv_timeout_ms")
        {
            int parsed = 0;
            if (!parseInt(value, parsed) || parsed < 3000 || parsed > 120000)
            {
                cfg.error = "recv_timeout_ms 必须在 3000 到 120000 之间";
                return true;
            }
            cfg.recvTimeoutMs = parsed;
            return true;
        }
        if (key == "max_width" || key == "max-width")
        {
            int parsed = 0;
            if (!parseInt(value, parsed) || parsed < 0 || parsed > 7680)
            {
                cfg.error = "max_width 必须在 0 到 7680 之间，0 表示不缩放";
                return true;
            }
            cfg.maxWidth = parsed;
            return true;
        }
        if (key == "no-hw-encode")
        {
            cfg.hwEncode = false;
            return true;
        }
        if (key == "hw_encode" || key == "hw-encode")
        {
            cfg.hwEncode = value != "0" && value != "false" && value != "off";
            return true;
        }
        if (key == "no-tray")
        {
            cfg.enableTray = false;
            return true;
        }
        if (key == "tray" || key == "enable_tray")
        {
            cfg.enableTray = value != "0" && value != "false" && value != "off";
            return true;
        }
        if (key == "receive_dir" || key == "receive-dir")
        {
            if (!value.empty())
            {
                cfg.receiveDir = value;
            }
            return true;
        }
        if (key == "room")
        {
            cfg.room = value;
            return true;
        }
        if (key == "relay")
        {
            const auto colon = value.rfind(':');
            if (colon == std::string::npos || colon == 0)
            {
                cfg.error = "relay 要写成 主机:端口";
                return true;
            }
            int parsed = 0;
            if (!parseInt(value.substr(colon + 1), parsed) || parsed <= 0 || parsed > 65535)
            {
                cfg.error = "relay 端口必须在 1 到 65535 之间";
                return true;
            }
            cfg.relayHost = value.substr(0, colon);
            cfg.relayPort = static_cast<unsigned short>(parsed);
            return true;
        }
        if (key == "no-advertise")
        {
            cfg.advertiseDirect = false;
            return true;
        }
        if (key == "advertise")
        {
            cfg.advertiseDirect = value != "0" && value != "false";
            return true;
        }
        if (key == "tls")
        {
            cfg.useTls = value.empty() || (value != "0" && value != "false");
            return true;
        }
        if (key == "tls_cert" || key == "tls-cert")
        {
            cfg.tlsCert = value;
            return true;
        }
        if (key == "tls_key" || key == "tls-key")
        {
            cfg.tlsKey = value;
            return true;
        }
        if (key == "tls_ca" || key == "tls-ca")
        {
            cfg.tlsCa = value;
            return true;
        }
        if (key == "stun")
        {
            const auto colon = value.rfind(':');
            if (colon == std::string::npos || colon == 0)
            {
                cfg.stunHost = value;
                return true;
            }
            int parsed = 0;
            if (!parseInt(value.substr(colon + 1), parsed) || parsed <= 0 || parsed > 65535)
            {
                cfg.error = "stun 端口必须在 1 到 65535 之间";
                return true;
            }
            cfg.stunHost = value.substr(0, colon);
            cfg.stunPort = static_cast<unsigned short>(parsed);
            return true;
        }
        if (key == "log_level" || key == "log-level")
        {
            cfg.logLevel = value;
            return true;
        }
        if (key == "log_file" || key == "log-file")
        {
            cfg.logFile = value;
            return true;
        }
        return false;
    }
};
