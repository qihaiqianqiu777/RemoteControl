#include "relay_session.hpp"

#include "config.hpp"
#include "log.hpp"
#include "socket_utils.hpp"

#include <chrono>
#include <iostream>
#include <thread>


int main(int argc, char **argv)
{
    AppConfig config = AppConfig::load(argc, argv);
    if (config.showHelp)
    {
        std::cout << "RemoteRelay [--port N] [--log-level info] [--log-file path]\n"
                     "一个房间一个主机，可以同时接多个观看端。\n"
                     "主机先留一条控制连接。每来一个观看端，主机再连一条数据连接，中继只做字节转发。\n"
                     "中继不会打洞。两边都要能连到这台机器。\n";
        return 0;
    }
    Log::configure(config.logLevel, config.logFile);
    if (!config.error.empty())
    {
        Log::error(config.error);
        return 1;
    }
    if (!SocketUtils::init())
    {
        return 1;
    }

    const SOCKET listenSock = SocketUtils::createTcpSocket();
    if (listenSock == INVALID_SOCKET || !SocketUtils::bindAndListen(listenSock, config.port))
    {
        SocketUtils::closeSocket(listenSock);
        SocketUtils::cleanup();
        return 1;
    }
    Log::info("relay listening on 0.0.0.0:" + std::to_string(config.port));

    while (true)
    {
        const SOCKET sock = SocketUtils::acceptClient(listenSock);
        if (sock == INVALID_SOCKET)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            continue;
        }
        std::thread([sock]() { handleRelayClient(sock); }).detach();
    }
}
