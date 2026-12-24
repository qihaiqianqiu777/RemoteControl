#!/usr/bin/env bash
set -euo pipefail

# RemoteRelay 一键部署脚本（适用于任意有公网 IP 的 Linux 云服务器，自动注册 systemd 开机自启）
# 用法：sudo bash deploy/install_relay_systemd.sh [端口号，默认9999]

PORT="${1:-9999}"
INSTALL_DIR="/opt/remotecontrol-relay"
BIN_PATH="${INSTALL_DIR}/RemoteRelay"

if [ "$(id -u)" -ne 0 ]; then
  echo "请使用 sudo 运行：sudo bash $0 ${PORT}"
  exit 1
fi

mkdir -p "${INSTALL_DIR}"

if [ -f "./RemoteRelay" ]; then
  cp "./RemoteRelay" "${BIN_PATH}"
elif [ -f "./build/RemoteRelay" ]; then
  cp "./build/RemoteRelay" "${BIN_PATH}"
else
  echo "未在当前目录找到 RemoteRelay 可执行文件。"
  echo "请先从 GitHub Releases 下载 RemoteControl-linux-x64.tar.gz 并解压，再在解压目录运行本脚本。"
  exit 1
fi

chmod +x "${BIN_PATH}"

cat >/etc/systemd/system/remotecontrol-relay.service <<EOF
[Unit]
Description=RemoteControl Relay Server
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
ExecStart=${BIN_PATH} --port ${PORT}
Restart=always
RestartSec=3
LimitNOFILE=65535

[Install]
WantedBy=multi-user.target
EOF

systemctl daemon-reload
systemctl enable --now remotecontrol-relay.service

echo ""
echo "RemoteRelay 已启动并设为开机自启！"
echo "监听端口：TCP ${PORT}（请确保云服务器安全组/防火墙已放行 TCP ${PORT}）"
echo "查看状态：systemctl status remotecontrol-relay"
echo "查看日志：journalctl -u remotecontrol-relay -f"
