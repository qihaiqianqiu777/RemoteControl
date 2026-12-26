package com.remotecontrol.android.net

import com.remotecontrol.android.AppLogger

import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.DataInputStream
import java.io.IOException
import java.net.InetSocketAddress
import java.net.Socket
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger

object Cmd {
    const val AUTH_CHALLENGE = 100
    const val AUTH_RESPONSE = 101
    const val AUTH_OK = 102
    const val AUTH_FAIL = 103
    const val HEARTBEAT = 110
    const val STREAM_INFO = 120
    const val SET_BITRATE = 130
    const val RELAY_HELLO = 140
    const val RELAY_CANDIDATE = 142
    const val RELAY_PROCEED = 144
    const val VIDEO_PACKET = 210
    const val MOUSE_MOVE = 300
    const val MOUSE_BUTTON = 301
    const val MOUSE_WHEEL = 302
    const val KEY = 303
    const val CLIPBOARD_TEXT = 400
    const val FILE_BEGIN = 410
    const val FILE_CHUNK = 411
    const val FILE_END = 412
    const val FILE_ACK = 413
    const val DISCONNECT = 600

    const val MAGIC = 0x55AA77CC
    const val MAX_BODY_LEN = 40 * 1024 * 1024
    const val AUTH_TOKEN_LEN = 32
    const val FILE_CHUNK_BYTES = 64 * 1024
}

data class RawPacket(val cmd: Int, val body: ByteArray)

data class SessionConfig(
    val useRelay: Boolean,
    val host: String,
    val port: Int,
    val room: String,
    val secret: String
)

interface RemoteSessionListener {
    fun onStatus(status: String)
    fun onStreamInfo(captureW: Int, captureH: Int, frameW: Int, frameH: Int)
    fun onVideoFrame(pts: Long, flags: Int, h264: ByteArray, offset: Int, len: Int)
    fun onRemoteClipboard(text: String)
    fun onFileAck(transferId: Int, status: Int, message: String)
    fun onDisconnected(reason: String)
}

class RemoteClientSession(
    private val config: SessionConfig,
    private val listener: RemoteSessionListener
) {
    private val running = AtomicBoolean(false)
    private val sendQueue = LinkedBlockingQueue<RawPacket>(512)
    private val crypto = StreamCipher()
    private val nextTransferId = AtomicInteger(1)

    @Volatile
    private var socket: Socket? = null
    private var recvThread: Thread? = null
    private var sendThread: Thread? = null

    fun start() {
        if (!running.compareAndSet(false, true)) return
        recvThread = Thread({ runSession() }, "rc-recv").apply { start() }
    }

    fun stop() {
        if (!running.compareAndSet(true, false)) return
        sendQueue.clear()
        try {
            socket?.close()
        } catch (_: Exception) {
        }
        sendThread?.interrupt()
        recvThread?.interrupt()
    }

    fun sendMouseMove(x: Int, y: Int) {
        enqueueInts(Cmd.MOUSE_MOVE, x, y)
    }

    fun sendMouseButton(button: Int, down: Boolean) {
        enqueueInts(Cmd.MOUSE_BUTTON, button, if (down) 1 else 0)
    }

    fun sendMouseWheel(delta: Int) {
        enqueueInts(Cmd.MOUSE_WHEEL, delta)
    }

    fun sendKey(qtKey: Int, down: Boolean) {
        enqueueInts(Cmd.KEY, qtKey, if (down) 1 else 0)
    }

    fun sendBitrate(bps: Int) {
        enqueueInts(Cmd.SET_BITRATE, bps)
    }

    fun sendClipboard(text: String) {
        val bytes = text.toByteArray(Charsets.UTF_8)
        if (bytes.isEmpty() || bytes.size > 256 * 1024) return
        enqueue(Cmd.CLIPBOARD_TEXT, bytes)
    }

    fun sendFile(fileName: String, totalSize: Long, streamProvider: () -> java.io.InputStream?, onProgress: (Int) -> Unit) {
        Thread({
            val transferId = nextTransferId.getAndIncrement()
            val nameBytes = fileName.toByteArray(Charsets.UTF_8)
            val beginBuf = ByteBuffer.allocate(4 + 8 + nameBytes.size).order(ByteOrder.LITTLE_ENDIAN)
            beginBuf.putInt(transferId)
            beginBuf.putLong(totalSize)
            beginBuf.put(nameBytes)
            enqueueBlocking(Cmd.FILE_BEGIN, beginBuf.array())

            val input = streamProvider()
            if (input == null) {
                listener.onFileAck(transferId, -1, "无法读取手机文件")
                return@Thread
            }

            try {
                input.use { ins ->
                    val chunk = ByteArray(Cmd.FILE_CHUNK_BYTES)
                    var sent = 0L
                    while (running.get()) {
                        val n = ins.read(chunk)
                        if (n <= 0) break
                        val body = ByteBuffer.allocate(4 + n).order(ByteOrder.LITTLE_ENDIAN)
                        body.putInt(transferId)
                        body.put(chunk, 0, n)
                        enqueueBlocking(Cmd.FILE_CHUNK, body.array())
                        sent += n
                        if (totalSize > 0) {
                            onProgress(((sent * 100L) / totalSize).toInt().coerceIn(0, 100))
                        }
                    }
                }
                val endBuf = ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN)
                endBuf.putInt(transferId)
                enqueueBlocking(Cmd.FILE_END, endBuf.array())
            } catch (e: Exception) {
                listener.onFileAck(transferId, -1, "上传失败: ${e.message}")
            }
        }, "rc-upload").start()
    }

    private fun enqueueInts(cmd: Int, vararg values: Int) {
        val buf = ByteBuffer.allocate(values.size * 4).order(ByteOrder.LITTLE_ENDIAN)
        for (v in values) buf.putInt(v)
        enqueue(cmd, buf.array())
    }

    private fun enqueue(cmd: Int, body: ByteArray) {
        if (!running.get()) return
        if (cmd == Cmd.MOUSE_MOVE && sendQueue.size > 64) {
            return // 触控移动高频时优先丢弃陈旧点
        }
        sendQueue.offer(RawPacket(cmd, body))
    }

    private fun enqueueBlocking(cmd: Int, body: ByteArray) {
        if (!running.get()) return
        try {
            sendQueue.put(RawPacket(cmd, body))
        } catch (_: InterruptedException) {
        }
    }

    private fun runSession() {
        try {
            AppLogger.i("Net", "开始 TCP 连接 ${config.host}:${config.port} (useRelay=${config.useRelay}, room=${config.room})")
            listener.onStatus("正在连接 ${config.host}:${config.port}...")
            val sock = Socket()
            sock.tcpNoDelay = true
            sock.connect(InetSocketAddress(config.host, config.port), 6000)
            sock.soTimeout = 15000
            socket = sock

            val input = DataInputStream(BufferedInputStream(sock.getInputStream(), 64 * 1024))
            val output = BufferedOutputStream(sock.getOutputStream(), 64 * 1024)

            if (config.useRelay) {
                AppLogger.i("Relay", "TCP 已连接，进入中继房间: ${config.room}")
                listener.onStatus("正在进入中继房间 ${config.room}...")
                val roomBytes = config.room.toByteArray(Charsets.UTF_8)
                val hello = ByteArray(1 + roomBytes.size + 1)
                hello[0] = 2 // kRoleViewer
                System.arraycopy(roomBytes, 0, hello, 1, roomBytes.size)
                hello[hello.size - 1] = 0
                writePacket(output, Cmd.RELAY_HELLO, hello, encrypt = false)

                val first = readPacket(input, decrypt = false)
                if (first.cmd == Cmd.RELAY_CANDIDATE) {
                    writePacket(output, Cmd.RELAY_PROCEED, ByteArray(0), encrypt = false)
                } else if (first.cmd != Cmd.AUTH_CHALLENGE) {
                    throw IOException("中继握手异常 (cmd=${first.cmd})")
                } else {
                    performAuthAfterChallenge(first, input, output)
                    startLoops(input, output)
                    return
                }
            }

            listener.onStatus("正在验证共享密钥...")
            val challenge = readPacket(input, decrypt = false)
            performAuthAfterChallenge(challenge, input, output)
            startLoops(input, output)
        } catch (e: Exception) {
            AppLogger.e("Net", "会话异常中断", e)
            if (running.get()) {
                listener.onDisconnected(e.message ?: "连接已断开")
            }
        } finally {
            running.set(false)
            crypto.reset()
            try {
                socket?.close()
            } catch (_: Exception) {
            }
        }
    }

    private fun performAuthAfterChallenge(challenge: RawPacket, input: DataInputStream, output: BufferedOutputStream) {
        if (challenge.cmd != Cmd.AUTH_CHALLENGE || challenge.body.size != Cmd.AUTH_TOKEN_LEN) {
            throw IOException("服务端握手包格式无效")
        }
        val mac = AuthCrypto.hmacSha256(config.secret.toByteArray(Charsets.UTF_8), challenge.body)
        writePacket(output, Cmd.AUTH_RESPONSE, mac, encrypt = false)

        val reply = readPacket(input, decrypt = false)
        if (reply.cmd != Cmd.AUTH_OK) {
            throw IOException("共享密钥认证失败，请检查密钥是否与电脑端一致")
        }
        crypto.enable(isHost = false, secret = config.secret, nonce32 = challenge.body)
        AppLogger.i("Auth", "共享密钥认证通过，端到端加密已启用")
        listener.onStatus("已连接")
    }

    private fun startLoops(input: DataInputStream, output: BufferedOutputStream) {
        sendThread = Thread({
            try {
                while (running.get()) {
                    val pkt = sendQueue.take()
                    writePacket(output, pkt.cmd, pkt.body, encrypt = true)
                }
            } catch (_: Exception) {
            }
        }, "rc-send").apply { start() }

        while (running.get()) {
            val pkt = readPacket(input, decrypt = true)
            when (pkt.cmd) {
                Cmd.STREAM_INFO -> {
                    if (pkt.body.size >= 16) {
                        val bb = ByteBuffer.wrap(pkt.body).order(ByteOrder.LITTLE_ENDIAN)
                        listener.onStreamInfo(bb.int, bb.int, bb.int, bb.int)
                    }
                }
                Cmd.VIDEO_PACKET -> {
                    if (pkt.body.size > 20) {
                        val bb = ByteBuffer.wrap(pkt.body, 0, 20).order(ByteOrder.LITTLE_ENDIAN)
                        val pts = bb.long
                        bb.int // time_base_num
                        bb.int // time_base_den
                        val flags = bb.int
                        listener.onVideoFrame(pts, flags, pkt.body, 20, pkt.body.size - 20)
                    }
                }
                Cmd.CLIPBOARD_TEXT -> {
                    if (pkt.body.isNotEmpty()) {
                        listener.onRemoteClipboard(String(pkt.body, Charsets.UTF_8))
                    }
                }
                Cmd.FILE_ACK -> {
                    if (pkt.body.size >= 8) {
                        val bb = ByteBuffer.wrap(pkt.body).order(ByteOrder.LITTLE_ENDIAN)
                        val tid = bb.int
                        val status = bb.int
                        val msg = String(pkt.body, 8, pkt.body.size - 8, Charsets.UTF_8)
                        listener.onFileAck(tid, status, msg)
                    }
                }
                Cmd.HEARTBEAT -> {
                    // 保活包，无需额外处理
                }
                Cmd.DISCONNECT -> {
                    AppLogger.w("Net", "收到电脑端主动断开指令")
                    listener.onDisconnected("电脑端已断开连接")
                    return
                }
            }
        }
    }

    private fun writePacket(output: BufferedOutputStream, cmd: Int, body: ByteArray, encrypt: Boolean) {
        val wireBody = if (encrypt && crypto.enabled) crypto.seal(cmd, body) else body
        val header = ByteBuffer.allocate(12).order(ByteOrder.LITTLE_ENDIAN)
        header.putInt(Cmd.MAGIC)
        header.putInt(cmd)
        header.putInt(wireBody.size)
        output.write(header.array())
        if (wireBody.isNotEmpty()) {
            output.write(wireBody)
        }
        output.flush()
    }

    private fun readPacket(input: DataInputStream, decrypt: Boolean): RawPacket {
        val hdrBytes = ByteArray(12)
        input.readFully(hdrBytes)
        val hdr = ByteBuffer.wrap(hdrBytes).order(ByteOrder.LITTLE_ENDIAN)
        val magic = hdr.int
        val cmd = hdr.int
        val len = hdr.int
        if (magic != Cmd.MAGIC) {
            throw IOException("协议魔数错误")
        }
        if (len < 0 || len > Cmd.MAX_BODY_LEN) {
            throw IOException("数据包长度非法: $len")
        }
        val body = ByteArray(len)
        if (len > 0) {
            input.readFully(body)
        }
        if (decrypt && crypto.enabled) {
            val plain = crypto.open(cmd, body) ?: throw IOException("数据包解密或完整性校验失败")
            return RawPacket(cmd, plain)
        }
        return RawPacket(cmd, body)
    }
}
