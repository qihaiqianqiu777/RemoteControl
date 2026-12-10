#pragma once

#include "socket_utils.hpp"

// 一条已经 accept 的中继连接。读完 HELLO 后按角色进入控制、观看或数据转发。
void handleRelayClient(SOCKET sock);
