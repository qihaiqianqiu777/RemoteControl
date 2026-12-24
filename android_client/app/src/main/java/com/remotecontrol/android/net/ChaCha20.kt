package com.remotecontrol.android.net

import java.nio.ByteBuffer
import java.nio.ByteOrder
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec

/**
 * 与 C++ common/chacha20.hpp + common/stream_crypto.hpp 逐字节兼容的 RFC 8439 ChaCha20 + HMAC-SHA256 会话加密。
 */
object ChaCha20 {
    private fun rotl32(v: Int, n: Int): Int = (v shl n) or (v ushr (32 - n))

    private fun quarterRound(s: IntArray, a: Int, b: Int, c: Int, d: Int) {
        s[a] += s[b]; s[d] = rotl32(s[d] xor s[a], 16)
        s[c] += s[d]; s[b] = rotl32(s[b] xor s[c], 12)
        s[a] += s[b]; s[d] = rotl32(s[d] xor s[a], 8)
        s[c] += s[d]; s[b] = rotl32(s[b] xor s[c], 7)
    }

    private fun load32Le(src: ByteArray, offset: Int): Int {
        return (src[offset].toInt() and 0xFF) or
            ((src[offset + 1].toInt() and 0xFF) shl 8) or
            ((src[offset + 2].toInt() and 0xFF) shl 16) or
            ((src[offset + 3].toInt() and 0xFF) shl 24)
    }

    private fun store32Le(dst: ByteArray, offset: Int, value: Int) {
        dst[offset] = (value and 0xFF).toByte()
        dst[offset + 1] = ((value ushr 8) and 0xFF).toByte()
        dst[offset + 2] = ((value ushr 16) and 0xFF).toByte()
        dst[offset + 3] = ((value ushr 24) and 0xFF).toByte()
    }

    fun crypt(key: ByteArray, nonce12: ByteArray, initialCounter: Int, input: ByteArray, inOffset: Int = 0, len: Int = input.size): ByteArray {
        val output = ByteArray(len)
        val state = IntArray(16)
        val working = IntArray(16)
        val block = ByteArray(64)

        state[0] = 0x61707865
        state[1] = 0x3320646e
        state[2] = 0x79622d32
        state[3] = 0x6b206574
        for (i in 0 until 8) {
            state[4 + i] = load32Le(key, i * 4)
        }
        state[13] = load32Le(nonce12, 0)
        state[14] = load32Le(nonce12, 4)
        state[15] = load32Le(nonce12, 8)

        var blockCounter = initialCounter
        var pos = 0
        while (pos < len) {
            state[12] = blockCounter++
            System.arraycopy(state, 0, working, 0, 16)
            for (r in 0 until 10) {
                quarterRound(working, 0, 4, 8, 12)
                quarterRound(working, 1, 5, 9, 13)
                quarterRound(working, 2, 6, 10, 14)
                quarterRound(working, 3, 7, 11, 15)
                quarterRound(working, 0, 5, 10, 15)
                quarterRound(working, 1, 6, 11, 12)
                quarterRound(working, 2, 7, 8, 13)
                quarterRound(working, 3, 4, 9, 14)
            }
            for (i in 0 until 16) {
                store32Le(block, i * 4, working[i] + state[i])
            }
            val take = minOf(64, len - pos)
            for (i in 0 until take) {
                output[pos + i] = (input[inOffset + pos + i].toInt() xor block[i].toInt()).toByte()
            }
            pos += take
        }
        return output
    }
}

object AuthCrypto {
    fun hmacSha256(key: ByteArray, data: ByteArray): ByteArray {
        val mac = Mac.getInstance("HmacSHA256")
        mac.init(SecretKeySpec(key, "HmacSHA256"))
        return mac.doFinal(data)
    }

    fun constantTimeEqual(a: ByteArray, aOff: Int, b: ByteArray, bOff: Int, len: Int): Boolean {
        var diff = 0
        for (i in 0 until len) {
            diff = diff or ((a[aOff + i].toInt() and 0xFF) xor (b[bOff + i].toInt() and 0xFF))
        }
        return diff == 0
    }
}

class StreamCipher {
    private var encKey = ByteArray(32)
    private var macKey = ByteArray(32)
    private var isHost = false
    private var sendCounter = 0L
    private var recvCounter = 0L
    @Volatile
    var enabled: Boolean = false
        private set

    fun enable(isHost: Boolean, secret: String, nonce32: ByteArray) {
        val prefix = "remote-control-session-v1".toByteArray(Charsets.UTF_8)
        val label = ByteArray(prefix.size + nonce32.size)
        System.arraycopy(prefix, 0, label, 0, prefix.size)
        System.arraycopy(nonce32, 0, label, prefix.size, nonce32.size)

        val master = AuthCrypto.hmacSha256(secret.toByteArray(Charsets.UTF_8), label)
        encKey = AuthCrypto.hmacSha256(master, "enc".toByteArray(Charsets.UTF_8))
        macKey = AuthCrypto.hmacSha256(master, "mac".toByteArray(Charsets.UTF_8))
        this.isHost = isHost
        this.sendCounter = 0L
        this.recvCounter = 0L
        this.enabled = true
    }

    fun reset() {
        enabled = false
        sendCounter = 0L
        recvCounter = 0L
    }

    @Synchronized
    fun seal(cmd: Int, plain: ByteArray): ByteArray {
        val counter = ++sendCounter
        val nonce = makeNonce(isHost, counter)
        val cipher = ChaCha20.crypt(encKey, nonce, 1, plain)
        val mac = macCover(cmd, counter, cipher, 0, cipher.size)

        val out = ByteArray(8 + cipher.size + 16)
        store64Le(out, 0, counter)
        if (cipher.isNotEmpty()) {
            System.arraycopy(cipher, 0, out, 8, cipher.size)
        }
        System.arraycopy(mac, 0, out, 8 + cipher.size, 16)
        return out
    }

    @Synchronized
    fun open(cmd: Int, sealed: ByteArray): ByteArray? {
        if (sealed.size < 24) return null
        val counter = load64Le(sealed, 0)
        if (counter != recvCounter + 1L) return null

        val cipherLen = sealed.size - 24
        val mac = macCover(cmd, counter, sealed, 8, cipherLen)
        if (!AuthCrypto.constantTimeEqual(mac, 0, sealed, 8 + cipherLen, 16)) {
            return null
        }

        val nonce = makeNonce(!isHost, counter)
        val plain = ChaCha20.crypt(encKey, nonce, 1, sealed, 8, cipherLen)
        recvCounter = counter
        return plain
    }

    private fun makeNonce(hostSide: Boolean, counter: Long): ByteArray {
        val nonce = ByteArray(12)
        nonce[0] = if (hostSide) 1 else 2
        store64Le(nonce, 4, counter)
        return nonce
    }

    private fun macCover(cmd: Int, counter: Long, cipher: ByteArray, cipherOff: Int, cipherLen: Int): ByteArray {
        val buf = ByteBuffer.allocate(4 + 8 + cipherLen).order(ByteOrder.LITTLE_ENDIAN)
        buf.putInt(cmd)
        buf.putLong(counter)
        if (cipherLen > 0) {
            buf.put(cipher, cipherOff, cipherLen)
        }
        return AuthCrypto.hmacSha256(macKey, buf.array())
    }

    private fun store64Le(dst: ByteArray, offset: Int, value: Long) {
        for (i in 0 until 8) {
            dst[offset + i] = ((value ushr (8 * i)) and 0xFFL).toByte()
        }
    }

    private fun load64Le(src: ByteArray, offset: Int): Long {
        var v = 0L
        for (i in 0 until 8) {
            v = v or ((src[offset + i].toLong() and 0xFFL) shl (8 * i))
        }
        return v
    }
}
