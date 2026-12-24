package com.remotecontrol.android.video

import android.media.MediaCodec
import android.media.MediaFormat
import android.view.Surface

/**
 * 基于 Android 原生 MediaCodec 的 H.264 Annex-B 硬件解码器，直接渲染到 Surface，低延迟低功耗。
 */
class H264HardwareDecoder {
    private var codec: MediaCodec? = null
    private var configuredWidth = 0
    private var configuredHeight = 0
    private val bufferInfo = MediaCodec.BufferInfo()

    @Synchronized
    fun configure(surface: Surface, width: Int, height: Int) {
        if (width <= 0 || height <= 0) return
        if (codec != null && configuredWidth == width && configuredHeight == height) {
            return
        }
        release()
        try {
            val format = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, width, height)
            format.setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, width * height)
            val decoder = MediaCodec.createDecoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
            decoder.configure(format, surface, null, 0)
            decoder.start()
            codec = decoder
            configuredWidth = width
            configuredHeight = height
        } catch (_: Exception) {
            release()
        }
    }

    @Synchronized
    fun decodeFrame(h264: ByteArray, offset: Int, len: Int, ptsUs: Long) {
        val decoder = codec ?: return
        if (len <= 0) return
        try {
            val inIdx = decoder.dequeueInputBuffer(10_000)
            if (inIdx >= 0) {
                val inputBuf = decoder.getInputBuffer(inIdx)
                if (inputBuf != null) {
                    inputBuf.clear()
                    if (inputBuf.capacity() >= len) {
                        inputBuf.put(h264, offset, len)
                        decoder.queueInputBuffer(inIdx, 0, len, ptsUs.coerceAtLeast(0L), 0)
                    } else {
                        decoder.queueInputBuffer(inIdx, 0, 0, 0L, 0)
                    }
                }
            }
            while (true) {
                val outIdx = decoder.dequeueOutputBuffer(bufferInfo, 0)
                if (outIdx >= 0) {
                    decoder.releaseOutputBuffer(outIdx, true)
                } else {
                    break
                }
            }
        } catch (_: Exception) {
            // 忽略单帧异常，等待下一个 IDR 关键帧恢复
        }
    }

    @Synchronized
    fun release() {
        try {
            codec?.stop()
        } catch (_: Exception) {
        }
        try {
            codec?.release()
        } catch (_: Exception) {
        }
        codec = null
        configuredWidth = 0
        configuredHeight = 0
    }
}
