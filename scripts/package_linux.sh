#!/usr/bin/env bash
set -euo pipefail

BUILD_DIR="${1:-build-release}"
OUT_DIR="${2:-dist}"
STAGE_DIR="${OUT_DIR}/RemoteControl-linux-x64"

cmake -S . -B "${BUILD_DIR}" -DCMAKE_BUILD_TYPE=Release
cmake --build "${BUILD_DIR}" -j"$(nproc)"
ctest --test-dir "${BUILD_DIR}" --output-on-failure

rm -rf "${STAGE_DIR}"
mkdir -p "${STAGE_DIR}"

cp "${BUILD_DIR}/RemoteQtClient" "${STAGE_DIR}/"
cp "${BUILD_DIR}/RemoteServer" "${STAGE_DIR}/"
cp "${BUILD_DIR}/RemoteRelay" "${STAGE_DIR}/"
[ -f config.example.ini ] && cp config.example.ini "${STAGE_DIR}/"
[ -f README.md ] && cp README.md "${STAGE_DIR}/"

mkdir -p "${OUT_DIR}"
tar -czf "${OUT_DIR}/RemoteControl-linux-x64.tar.gz" -C "${OUT_DIR}" "RemoteControl-linux-x64"
echo "Linux package created: ${OUT_DIR}/RemoteControl-linux-x64.tar.gz"
