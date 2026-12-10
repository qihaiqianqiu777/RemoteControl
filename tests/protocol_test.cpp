#include "auth.hpp"
#include "bmp_utils.hpp"
#include "chacha20.hpp"
#include "config.hpp"
#include "net_discover.hpp"
#include "protocol.hpp"
#include "recent_store.hpp"
#include "remote_keys.hpp"
#include "read_exact.hpp"
#include "stream_crypto.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int g_failed = 0;

void check(bool condition, const char *text, int line)
{
    if (!condition)
    {
        std::cerr << "FAIL " << line << ": " << text << std::endl;
        ++g_failed;
    }
}

std::string hex(const uint8_t *data, std::size_t n)
{
    static const char *digits = "0123456789abcdef";
    std::string out;
    out.resize(n * 2);
    for (std::size_t i = 0; i < n; ++i)
    {
        out[i * 2] = digits[data[i] >> 4];
        out[i * 2 + 1] = digits[data[i] & 0x0F];
    }
    return out;
}

void expectHash(const char *label, const uint8_t actual[32], const char *expected)
{
    const std::string got = hex(actual, 32);
    if (got != expected)
    {
        std::cerr << "FAIL hash " << label << "\n  got " << got << "\n  exp " << expected << std::endl;
        ++g_failed;
    }
}

void testSha256()
{
    uint8_t out[32];
    AuthCrypto::sha256(nullptr, 0, out);
    expectHash("empty", out, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    const std::string abc = "abc";
    AuthCrypto::sha256(abc, out);
    expectHash("abc", out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    const std::string longer = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    AuthCrypto::sha256(longer, out);
    expectHash("longer", out, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
}

void testHmac()
{
    uint8_t out[32];
    const uint8_t key1[20] = {
        0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b,
        0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b};
    const std::string data1 = "Hi There";
    AuthCrypto::hmacSha256(key1, sizeof(key1), reinterpret_cast<const uint8_t *>(data1.data()), data1.size(), out);
    expectHash("hmac1", out, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");

    const std::string key2 = "Jefe";
    const std::string data2 = "what do ya want for nothing?";
    AuthCrypto::hmacSha256(key2, reinterpret_cast<const uint8_t *>(data2.data()), data2.size(), out);
    expectHash("hmac2", out, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

    const std::string longKey(80, 'k');
    const std::string msg = "payload";
    uint8_t viaLong[32];
    uint8_t viaHash[32];
    uint8_t hashedKey[32];
    AuthCrypto::hmacSha256(longKey, reinterpret_cast<const uint8_t *>(msg.data()), msg.size(), viaLong);
    AuthCrypto::sha256(longKey, hashedKey);
    AuthCrypto::hmacSha256(hashedKey, sizeof(hashedKey), reinterpret_cast<const uint8_t *>(msg.data()), msg.size(), viaHash);
    check(std::memcmp(viaLong, viaHash, 32) == 0, "long hmac key matches hashed key", __LINE__);

    uint8_t other[32];
    const uint8_t nonceA[4] = {1, 2, 3, 4};
    const uint8_t nonceB[4] = {1, 2, 3, 5};
    AuthCrypto::hmacSha256(key2, nonceA, sizeof(nonceA), out);
    AuthCrypto::hmacSha256(key2, nonceB, sizeof(nonceB), other);
    check(!AuthCrypto::constantTimeEqual(out, other, 32), "different nonce changes mac", __LINE__);
    check(AuthCrypto::constantTimeEqual(out, out, 32), "mac equals itself", __LINE__);
    other[0] = static_cast<uint8_t>(out[0] ^ 0x01);
    std::memcpy(other + 1, out + 1, 31);
    check(!AuthCrypto::constantTimeEqual(out, other, 32), "one bit difference", __LINE__);
}

void testPackets()
{
    std::vector<char> body = {'a', '\0', 'b', '\n'};
    const std::vector<char> raw = Protocol::makePacket(CMD_HEARTBEAT, body);
    check(raw.size() == sizeof(PacketHeader) + body.size(), "packet size", __LINE__);

    Packet packet;
    std::size_t used = 0;
    check(Protocol::tryConsume(raw.data(), raw.size(), used, packet) == FrameStatus::Ok, "roundtrip ok", __LINE__);
    check(used == raw.size(), "consumed all", __LINE__);
    check(packet.header.magic == Protocol::MAGIC, "magic", __LINE__);
    check(packet.header.cmd == CMD_HEARTBEAT, "cmd", __LINE__);
    check(packet.body == body, "body with embedded nul", __LINE__);

    const std::vector<char> second = Protocol::makePacket(CMD_VIDEO_PACKET, {'x'});
    std::vector<char> sticky = raw;
    sticky.insert(sticky.end(), second.begin(), second.end());
    Packet firstPacket;
    Packet secondPacket;
    std::size_t firstUsed = 0;
    std::size_t secondUsed = 0;
    check(Protocol::tryConsume(sticky.data(), sticky.size(), firstUsed, firstPacket) == FrameStatus::Ok, "sticky first", __LINE__);
    check(Protocol::tryConsume(sticky.data() + firstUsed, sticky.size() - firstUsed, secondUsed, secondPacket) == FrameStatus::Ok, "sticky second", __LINE__);
    check(firstPacket.header.cmd == CMD_HEARTBEAT, "sticky cmd1", __LINE__);
    check(secondPacket.body.size() == 1 && secondPacket.body[0] == 'x', "sticky body2", __LINE__);
    check(firstUsed + secondUsed == sticky.size(), "sticky consumed", __LINE__);

    check(Protocol::tryConsume(raw.data(), 5, used, packet) == FrameStatus::NeedMore, "split header", __LINE__);
    check(used == 0, "split consumes nothing", __LINE__);
    check(Protocol::tryConsume(raw.data(), sizeof(PacketHeader) - 1, used, packet) == FrameStatus::NeedMore, "header short", __LINE__);

    std::vector<char> bad = raw;
    bad[0] ^= 0x01;
    check(Protocol::tryConsume(bad.data(), bad.size(), used, packet) == FrameStatus::BadMagic, "bad magic", __LINE__);

    PacketHeader huge{};
    huge.magic = Protocol::MAGIC;
    huge.cmd = CMD_VIDEO_PACKET;
    huge.body_len = Protocol::kMaxBodyLen + 1;
    check(Protocol::tryConsume(reinterpret_cast<char *>(&huge), sizeof(huge), used, packet) == FrameStatus::BadLength, "huge body", __LINE__);

    const std::vector<char> emptyPacket = Protocol::makePacket(CMD_AUTH_OK, {});
    check(Protocol::tryConsume(emptyPacket.data(), emptyPacket.size(), used, packet) == FrameStatus::Ok, "empty body", __LINE__);
    check(packet.body.empty(), "empty body cleared", __LINE__);
    check(packet.header.cmd == CMD_AUTH_OK, "auth ok cmd", __LINE__);
}

void testVideoMeta()
{
    const char h264[] = {0x00, 0x00, 0x00, 0x01, 0x65};
    const std::vector<char> body = Protocol::makeVideoBody(42, 1, 10, Protocol::kVideoFlagKeyframe, h264, sizeof(h264));
    VideoPacketMeta meta{};
    const char *payload = nullptr;
    std::size_t payloadLen = 0;
    check(Protocol::parseVideoBody(body, meta, payload, payloadLen), "parse video", __LINE__);
    check(meta.pts == 42, "pts", __LINE__);
    check(meta.time_base_num == 1 && meta.time_base_den == 10, "time base", __LINE__);
    check(meta.flags == Protocol::kVideoFlagKeyframe, "keyframe flag", __LINE__);
    check(payloadLen == sizeof(h264), "h264 len", __LINE__);
    check(std::memcmp(payload, h264, sizeof(h264)) == 0, "h264 bytes", __LINE__);

    VideoPacketMeta broken{};
    broken.pts = 1;
    broken.time_base_num = 1;
    broken.time_base_den = 0;
    std::vector<char> bad(sizeof(broken));
    std::memcpy(bad.data(), &broken, sizeof(broken));
    check(!Protocol::parseVideoBody(bad, meta, payload, payloadLen), "reject zero time base", __LINE__);
    check(!Protocol::parseVideoBody(std::vector<char>(4), meta, payload, payloadLen), "short video body", __LINE__);
}

void testBmp()
{
    const unsigned char pixels[] = {1, 2, 3, 4, 5, 6, 7, 8};
    std::vector<char> bmp;
    check(buildBgraBmp(2, 1, pixels, sizeof(pixels), bmp), "bmp ok", __LINE__);
    check(bmp.size() == 54 + 8, "bmp size", __LINE__);

    BmpFileHeader file{};
    BmpInfoHeader info{};
    std::memcpy(&file, bmp.data(), sizeof(file));
    std::memcpy(&info, bmp.data() + sizeof(file), sizeof(info));
    check(file.bfType == 0x4D42, "BM", __LINE__);
    check(file.bfOffBits == 54, "offset", __LINE__);
    check(file.bfSize == bmp.size(), "file size field", __LINE__);
    check(info.biWidth == 2, "width", __LINE__);
    check(info.biHeight == -1, "top down", __LINE__);
    check(info.biBitCount == 32, "32 bit", __LINE__);
    check(info.biCompression == 0, "BI_RGB", __LINE__);

    const unsigned char *stored = reinterpret_cast<const unsigned char *>(bmp.data() + 54);
    check(stored[0] == 1 && stored[1] == 2 && stored[2] == 3 && stored[3] == 0xFF, "alpha forced", __LINE__);
    check(stored[7] == 0xFF, "second alpha forced", __LINE__);

    check(!buildBgraBmp(0, 1, pixels, sizeof(pixels), bmp), "reject zero width", __LINE__);
    check(!buildBgraBmp(2, 1, pixels, 4, bmp), "reject short pixels", __LINE__);
}

struct ScriptedRead
{
    std::vector<std::string> steps;
    std::size_t index = 0;

    IoStatus operator()(char *dst, int want, int &n)
    {
        if (index >= steps.size())
        {
            return IoStatus::Closed;
        }
        const std::string step = steps[index++];
        if (step == "TIMEOUT")
        {
            return IoStatus::Timeout;
        }
        if (step == "ERR")
        {
            return IoStatus::Error;
        }
        if (step == "CLOSED")
        {
            return IoStatus::Closed;
        }
        const int take = std::min(want, static_cast<int>(step.size()));
        std::memcpy(dst, step.data(), static_cast<std::size_t>(take));
        n = take;
        return IoStatus::Ok;
    }
};

void testReadExact()
{
    char buffer[8] = {};
    ScriptedRead split;
    split.steps = {"hel", "lo!!"};
    check(readExact(split, buffer, 5) == IoStatus::Ok, "split read", __LINE__);
    check(std::string(buffer, 5) == "hello", "assembled", __LINE__);

    ScriptedRead timeout;
    timeout.steps = {"ab", "TIMEOUT"};
    check(readExact(timeout, buffer, 4) == IoStatus::Timeout, "timeout", __LINE__);

    ScriptedRead closed;
    closed.steps = {"CLOSED"};
    check(readExact(closed, buffer, 1) == IoStatus::Closed, "closed", __LINE__);

    int calls = 0;
    const IoStatus zero = readExact(
        [&](char *, int, int &) -> IoStatus
        {
            ++calls;
            return IoStatus::Error;
        },
        buffer,
        0);
    check(zero == IoStatus::Ok && calls == 0, "zero length does not read", __LINE__);
    check(readExact(split, buffer, -1) == IoStatus::Error, "negative length", __LINE__);
}

void testChaChaAndStream()
{
    const uint8_t key[32] = {
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
        16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31};
    const uint8_t zeroKey[32] = {};
    const uint8_t zeroNonce[12] = {};
    uint8_t zeroOut[16]{};
    ChaCha20::crypt(zeroKey, zeroNonce, 0, nullptr, zeroOut, sizeof(zeroOut));
    check(hex(zeroOut, sizeof(zeroOut)) == "76b8e0ada0f13d90405d6ae55386bd28", "chacha20 zero keystream", __LINE__);

    const uint8_t nonce[12] = {0, 0, 0, 0, 0, 0, 0, 0x4a, 0, 0, 0, 0};
    const char *text = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    const std::size_t length = std::strlen(text);
    std::vector<uint8_t> out(length);
    ChaCha20::crypt(key, nonce, 1, reinterpret_cast<const uint8_t *>(text), out.data(), length);
    const char *expected =
        "6e2e359a2568f98041ba0728dd0d6981"
        "e97e7aec1d4360c20a27afccfd9fae0b"
        "f91b65c5524733ab8f593dabcd62b357"
        "1639d624e65152ab8f530c359f0861d8"
        "07ca0dbf500d6a6156a38e088a22b65e"
        "52bc514d16ccf806818ce91ab7793736"
        "5af90bbf74a35be6b40b8eedf2785e42"
        "874d";
    check(hex(out.data(), length) == expected, "chacha20 rfc vector", __LINE__);

    std::vector<uint8_t> roundtrip(length);
    ChaCha20::crypt(key, nonce, 1, out.data(), roundtrip.data(), length);
    check(std::memcmp(roundtrip.data(), text, length) == 0, "chacha20 roundtrip", __LINE__);

    const std::string secret = "test-secret";
    uint8_t sessionNonce[32];
    std::memset(sessionNonce, 7, sizeof(sessionNonce));
    StreamCipher host;
    StreamCipher viewer;
    host.enable(true, secret, sessionNonce);
    viewer.enable(false, secret, sessionNonce);
    const std::vector<char> plain = {'h', '2', '6', '4', '\0', 'x'};
    const std::vector<char> sealed = host.seal(CMD_VIDEO_PACKET, plain);
    check(sealed.size() == plain.size() + 24, "sealed overhead", __LINE__);
    std::vector<char> opened;
    check(viewer.open(CMD_VIDEO_PACKET, sealed, opened), "open sealed", __LINE__);
    check(opened == plain, "opened bytes", __LINE__);
    check(!viewer.open(CMD_VIDEO_PACKET, sealed, opened), "replay rejected", __LINE__);
    std::vector<char> tampered = host.seal(CMD_HEARTBEAT, {'a'});
    tampered.back() ^= 1;
    StreamCipher viewer2;
    viewer2.enable(false, secret, sessionNonce);
    check(!viewer2.open(CMD_HEARTBEAT, tampered, opened), "tamper rejected", __LINE__);
}

void testConfig()
{
    AppConfig defaults;
    check(defaults.host == "127.0.0.1", "default host", __LINE__);
    check(defaults.port == 9999, "default port", __LINE__);
    check(!defaults.hasSecret(), "empty secret rejected", __LINE__);

    AppConfig fromText;
    AppConfig::applyIniText(fromText, "# comment\n\nhost = 10.0.0.8\nport=2000\nsecret=fromfile1\nfps=12\nbitrate=2000000\nrecv_timeout_ms=4000\n");
    check(fromText.host == "10.0.0.8", "ini host", __LINE__);
    check(fromText.port == 2000, "ini port", __LINE__);
    check(fromText.secret == "fromfile1", "ini secret", __LINE__);
    check(fromText.fps == 12, "ini fps", __LINE__);
    check(fromText.hasSecret(), "ini secret length", __LINE__);

    const char *path = "protocol_test_config.ini";
    {
        std::ofstream out(path);
        out << "host=10.0.0.8\nport=2000\nsecret=fromfile1\nfps=12\nbitrate=2000000\nrecv_timeout_ms=4000\n";
    }

    char arg0[] = "protocol_test";
    char arg1[] = "--config";
    char arg2[] = "protocol_test_config.ini";
    char arg3[] = "--host";
    char arg4[] = "10.1.0.1";
    char arg5[] = "--secret";
    char arg6[] = "cli-secret";
    char *argv[] = {arg0, arg1, arg2, arg3, arg4, arg5, arg6};
    const AppConfig loaded = AppConfig::load(7, argv);
    check(loaded.error.empty(), "load error empty", __LINE__);
    check(loaded.host == "10.1.0.1", "cli overrides host", __LINE__);
    check(loaded.port == 2000, "port stays from file", __LINE__);
    check(loaded.secret == "cli-secret", "cli overrides secret", __LINE__);
    check(loaded.fps == 12, "fps stays from file", __LINE__);
    std::remove(path);

    char missing0[] = "protocol_test";
    char missing1[] = "--config";
    char missing2[] = "does-not-exist-remote.ini";
    char *missingArgv[] = {missing0, missing1, missing2};
    const AppConfig missing = AppConfig::load(3, missingArgv);
    check(!missing.error.empty(), "missing config errors", __LINE__);

    char bad0[] = "protocol_test";
    char bad1[] = "--port";
    char bad2[] = "0";
    char *badArgv[] = {bad0, bad1, bad2};
    const AppConfig bad = AppConfig::load(3, badArgv);
    check(!bad.error.empty(), "port 0 rejected", __LINE__);

    char help0[] = "protocol_test";
    char help1[] = "--help";
    char *helpArgv[] = {help0, help1};
    const AppConfig help = AppConfig::load(2, helpArgv);
    check(help.showHelp, "help flag", __LINE__);

    char tls0[] = "protocol_test";
    char tls1[] = "--tls";
    char tls2[] = "--no-advertise";
    char tls3[] = "--stun";
    char tls4[] = "stun.example:3478";
    char *tlsArgv[] = {tls0, tls1, tls2, tls3, tls4};
    const AppConfig tls = AppConfig::load(5, tlsArgv);
    check(tls.error.empty(), "tls flags parse", __LINE__);
    check(tls.useTls, "tls defaults on when flagged", __LINE__);
    check(!tls.advertiseDirect, "no-advertise", __LINE__);
    check(tls.stunHost == "stun.example", "stun host", __LINE__);
    check(tls.stunPort == 3478, "stun port", __LINE__);
}

void testDiscoverParsers()
{
    uint8_t packet[32] = {};
    packet[0] = 0x01;
    packet[1] = 0x01;
    packet[3] = 12;
    packet[4] = 0x21;
    packet[5] = 0x12;
    packet[6] = 0xA4;
    packet[7] = 0x42;
    packet[20] = 0x00;
    packet[21] = 0x20;
    packet[23] = 8;
    packet[25] = 0x01;
    const uint16_t xport = static_cast<uint16_t>(9999 ^ 0x2112);
    packet[26] = static_cast<uint8_t>(xport >> 8);
    packet[27] = static_cast<uint8_t>(xport & 0xFF);
    const uint32_t xaddr = 0x01020304u ^ 0x2112A442u;
    packet[28] = static_cast<uint8_t>(xaddr >> 24);
    packet[29] = static_cast<uint8_t>(xaddr >> 16);
    packet[30] = static_cast<uint8_t>(xaddr >> 8);
    packet[31] = static_cast<uint8_t>(xaddr);
    const auto mapped = NetDiscover::parseStunBindingResponse(packet, sizeof(packet));
    check(mapped.ok, "stun xor-mapped", __LINE__);
    check(mapped.ip == "1.2.3.4", "stun ip", __LINE__);
    check(mapped.port == 9999, "stun port", __LINE__);

    uint8_t bad[4] = {0, 1, 0, 0};
    check(!NetDiscover::parseStunBindingResponse(bad, sizeof(bad)).ok, "short stun rejected", __LINE__);

    const std::string ssdp = "HTTP/1.1 200 OK\r\nLOCATION: http://192.168.1.1:5000/desc.xml\r\n\r\n";
    check(NetDiscover::parseSsdpLocation(ssdp) == "http://192.168.1.1:5000/desc.xml", "ssdp location", __LINE__);
    check(NetDiscover::parseSsdpLocation("HTTP/1.1 200 OK\r\n").empty(), "ssdp missing", __LINE__);
    check(NetDiscover::parseControlUrl("<controlURL>http://192.168.1.1/ctl</controlURL>") == "http://192.168.1.1/ctl",
          "control url",
          __LINE__);
}

void testKeyMap()
{
    const auto comma = resolveRemoteKey(RemoteKey::Comma, 0);
    const auto less = resolveRemoteKey(RemoteKey::Less, 0);
    check(comma.kind == RemoteKeyKind::Named && comma.named == RemoteNamedKey::Comma, "comma key", __LINE__);
    check(less.kind == RemoteKeyKind::Named && less.named == RemoteNamedKey::Comma, "shifted comma is the same key", __LINE__);

    const auto bang = resolveRemoteKey(RemoteKey::Exclam, 0);
    const auto one = resolveRemoteKey('1', 0);
    check(bang.kind == RemoteKeyKind::Digit && bang.value == '1' && !bang.numpad, "exclam is digit 1", __LINE__);
    check(one.kind == RemoteKeyKind::Digit && one.value == '1' && !one.numpad, "digit 1", __LINE__);

    const auto star = resolveRemoteKey(RemoteKey::Asterisk, RemoteKey::KeypadModifier);
    const auto shifted8 = resolveRemoteKey(RemoteKey::Asterisk, 0);
    check(star.named == RemoteNamedKey::KpMultiply && star.numpad, "keypad star", __LINE__);
    check(shifted8.kind == RemoteKeyKind::Digit && shifted8.value == '8', "shift 8 star", __LINE__);

    const auto home = resolveRemoteKey(RemoteKey::Home, RemoteKey::KeypadModifier);
    check(home.named == RemoteNamedKey::Home, "keypad home stays home", __LINE__);
    const auto kp5 = resolveRemoteKey('5', RemoteKey::KeypadModifier);
    check(kp5.kind == RemoteKeyKind::Digit && kp5.numpad && kp5.value == '5', "keypad 5", __LINE__);

    const auto caps = resolveRemoteKey(RemoteKey::CapsLock, 0);
    check(caps.named == RemoteNamedKey::CapsLock, "caps lock", __LINE__);
    const auto page = resolveRemoteKey(RemoteKey::PageDown, 0);
    check(page.named == RemoteNamedKey::PageDown, "page down", __LINE__);
    const auto f12 = resolveRemoteKey(RemoteKey::F1 + 11, 0);
    check(f12.named == RemoteNamedKey::F && f12.value == 12, "f12", __LINE__);
    check(resolveRemoteKey(0x01ffffff, 0).kind == RemoteKeyKind::Unmapped, "unknown key dropped", __LINE__);
}

void testRecentStore()
{
    const std::string path = "protocol_recent_test.txt";
    std::remove(path.c_str());
    RecentTarget direct;
    direct.host = "127.0.0.1";
    direct.port = 9999;
    RecentTarget relay;
    relay.useRelay = true;
    relay.host = "relay.example";
    relay.port = 9998;
    relay.room = "demo room";
    relay.useTls = false;
    RecentStore::remember(path, direct);
    RecentStore::remember(path, relay);
    RecentStore::remember(path, direct);
    const auto items = RecentStore::load(path);
    check(items.size() == 2, "recent deduped", __LINE__);
    check(!items[0].useRelay && items[0].host == "127.0.0.1", "latest is direct", __LINE__);
    check(items[1].useRelay && items[1].room == "demo room", "relay kept", __LINE__);

    std::ifstream in(path);
    std::stringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();
    check(text.find("secret") == std::string::npos, "recent file has no secret field", __LINE__);
    check(text.find("super-secret-value") == std::string::npos, "planted secret absent", __LINE__);

    const auto left = RecentStore::removeAt(path, 0);
    check(left.size() == 1 && left[0].useRelay, "deleted the first recent row", __LINE__);
    std::remove(path.c_str());
}

} // namespace

int main()
{
    testSha256();
    testHmac();
    testPackets();
    testVideoMeta();
    testBmp();
    testReadExact();
    testChaChaAndStream();
    testConfig();
    testDiscoverParsers();
    testKeyMap();
    testRecentStore();

    if (g_failed != 0)
    {
        std::cerr << g_failed << " check(s) failed" << std::endl;
        return 1;
    }

    std::cout << "protocol tests passed" << std::endl;
    return 0;
}
