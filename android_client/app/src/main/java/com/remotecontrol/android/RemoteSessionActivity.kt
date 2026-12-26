package com.remotecontrol.android

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.view.Gravity
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowManager
import android.widget.Button
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.HorizontalScrollView
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import com.remotecontrol.android.net.RemoteClientSession
import com.remotecontrol.android.net.RemoteSessionListener
import com.remotecontrol.android.net.SessionConfig
import com.remotecontrol.android.ui.NativeTokens
import com.remotecontrol.android.video.H264HardwareDecoder
import kotlin.math.abs
import kotlin.math.roundToInt

class RemoteSessionActivity : AppCompatActivity(), SurfaceHolder.Callback, RemoteSessionListener {
    private lateinit var surfaceView: SurfaceView
    private lateinit var statusText: TextView
    private lateinit var modeBtn: Button

    private val decoder = H264HardwareDecoder()
    private var session: RemoteClientSession? = null

    @Volatile private var surfaceReady = false
    @Volatile private var captureWidth = 1920
    @Volatile private var captureHeight = 1080
    @Volatile private var frameWidth = 0
    @Volatile private var frameHeight = 0

    // 触控板模式 vs 直触模式
    private var touchpadMode = true
    private var cursorX = 960f
    private var cursorY = 540f
    private var lastTouchX = 0f
    private var lastTouchY = 0f
    private var downTouchX = 0f
    private var downTouchY = 0f
    private var downTimeMs = 0L
    private var maxPointerCount = 0
    private var twoFingerLastY = 0f

    private val filePicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            uploadSelectedFile(uri)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        AppLogger.init(this)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)

        val config = SessionConfig(
            useRelay = intent.getBooleanExtra("use_relay", false),
            host = intent.getStringExtra("host") ?: "",
            port = intent.getIntExtra("port", 9999),
            room = intent.getStringExtra("room") ?: "",
            secret = intent.getStringExtra("secret") ?: ""
        )

        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.BLACK)
        }

        surfaceView = SurfaceView(this).apply {
            holder.addCallback(this@RemoteSessionActivity)
            setOnTouchListener { _, ev -> handleTouch(ev) }
        }
        root.addView(
            surfaceView,
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )

        // 顶部悬浮控制条
        val barScroll = HorizontalScrollView(this).apply {
            isHorizontalScrollBarEnabled = false
        }
        val darkTokens = NativeTokens.Dark
        val toolbar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = GradientDrawable().apply {
                setColor(darkTokens.glass)
                cornerRadius = dp(999).toFloat()
                setStroke(dp(1), darkTokens.rimTop)
            }
            setPadding(dp(14), dp(6), dp(10), dp(6))
        }

        statusText = TextView(this).apply {
            text = "连接中..."
            setTextColor(darkTokens.tint)
            textSize = 12.5f
            typeface = NativeTokens.Type.semibold
            fontFeatureSettings = "tnum"
            setPadding(dp(4), 0, dp(12), 0)
        }
        toolbar.addView(statusText)

        modeBtn = toolBtn("模式: 触控板") {
            touchpadMode = !touchpadMode
            modeBtn.text = if (touchpadMode) "模式: 触控板" else "模式: 直触"
        }
        toolbar.addView(modeBtn, toolBtnParams())

        toolbar.addView(toolBtn("右键") {
            session?.sendMouseButton(3, true)
            session?.sendMouseButton(3, false)
        }, toolBtnParams())

        toolbar.addView(toolBtn("键盘/快捷键") { showKeyboardDialog() }, toolBtnParams())
        toolbar.addView(toolBtn("传文件") { filePicker.launch(arrayOf("*/*")) }, toolBtnParams())
        toolbar.addView(toolBtn("发剪贴板") { sendLocalClipboard() }, toolBtnParams())
        toolbar.addView(toolBtn("日志") { startActivity(android.content.Intent(this, LogViewerActivity::class.java)) }, toolBtnParams())
        toolbar.addView(toolBtn("断开", "#3B2220", "#F08C7B") { finish() }, toolBtnParams())

        barScroll.addView(toolbar)
        val barLp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.WRAP_CONTENT,
            FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.TOP or Gravity.CENTER_HORIZONTAL
        ).apply {
            topMargin = dp(10)
            leftMargin = dp(10)
            rightMargin = dp(10)
        }
        root.addView(barScroll, barLp)

        setContentView(root)

        session = RemoteClientSession(config, this).also { it.start() }
    }

    override fun onDestroy() {
        session?.stop()
        session = null
        decoder.release()
        super.onDestroy()
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        surfaceReady = true
        if (frameWidth > 0 && frameHeight > 0) {
            decoder.configure(holder.surface, frameWidth, frameHeight)
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        if (frameWidth > 0 && frameHeight > 0) {
            decoder.configure(holder.surface, frameWidth, frameHeight)
        }
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        surfaceReady = false
        decoder.release()
    }

    override fun onStatus(status: String) {
        runOnUiThread { statusText.text = status }
    }

    override fun onStreamInfo(captureW: Int, captureH: Int, frameW: Int, frameH: Int) {
        AppLogger.i("Video", "收到视频流信息: 采集 ${captureW}x${captureH}, 编码 ${frameW}x${frameH}")
        if (captureW > 0 && captureH > 0) {
            captureWidth = captureW
            captureHeight = captureH
            cursorX = captureW / 2f
            cursorY = captureH / 2f
        }
        frameWidth = frameW
        frameHeight = frameH
        if (surfaceReady && frameW > 0 && frameH > 0) {
            decoder.configure(surfaceView.holder.surface, frameW, frameH)
        }
        runOnUiThread {
            statusText.text = "${frameW}×${frameH}"
        }
    }

    override fun onVideoFrame(pts: Long, flags: Int, h264: ByteArray, offset: Int, len: Int) {
        if (surfaceReady) {
            decoder.decodeFrame(h264, offset, len, pts * 1000L)
        }
    }

    override fun onRemoteClipboard(text: String) {
        runOnUiThread {
            val cb = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
            cb?.setPrimaryClip(ClipData.newPlainText("RemoteControl", text))
            Toast.makeText(this, "已同步电脑剪贴板", Toast.LENGTH_SHORT).show()
        }
    }

    override fun onFileAck(transferId: Int, status: Int, message: String) {
        if (status == 0) AppLogger.i("File", "文件传输成功 #$transferId: $message") else AppLogger.e("File", "文件传输失败 #$transferId: $message")
        runOnUiThread {
            val tip = if (status == 0) "文件已保存到电脑：$message" else "文件传输失败：$message"
            Toast.makeText(this, tip, Toast.LENGTH_LONG).show()
            statusText.text = "${frameWidth}×${frameHeight}"
        }
    }

    override fun onDisconnected(reason: String) {
        AppLogger.w("Session", "远程会话结束: $reason")
        runOnUiThread {
            Toast.makeText(this, reason, Toast.LENGTH_LONG).show()
            finish()
        }
    }

    private fun handleTouch(ev: MotionEvent): Boolean {
        val s = session ?: return true
        val w = surfaceView.width.coerceAtLeast(1)
        val h = surfaceView.height.coerceAtLeast(1)

        if (!touchpadMode) {
            // 直触模式：直接映射坐标
            val x = ((ev.x / w) * captureWidth).roundToInt().coerceIn(0, captureWidth - 1)
            val y = ((ev.y / h) * captureHeight).roundToInt().coerceIn(0, captureHeight - 1)
            cursorX = x.toFloat()
            cursorY = y.toFloat()
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    s.sendMouseMove(x, y)
                    s.sendMouseButton(1, true)
                }
                MotionEvent.ACTION_MOVE -> s.sendMouseMove(x, y)
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> s.sendMouseButton(1, false)
            }
            return true
        }

        // 触控板模式
        when (ev.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                downTouchX = ev.x
                downTouchY = ev.y
                lastTouchX = ev.x
                lastTouchY = ev.y
                downTimeMs = System.currentTimeMillis()
                maxPointerCount = 1
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                maxPointerCount = maxOf(maxPointerCount, ev.pointerCount)
                if (ev.pointerCount >= 2) {
                    twoFingerLastY = (ev.getY(0) + ev.getY(1)) / 2f
                }
            }
            MotionEvent.ACTION_MOVE -> {
                if (ev.pointerCount >= 2) {
                    val midY = (ev.getY(0) + ev.getY(1)) / 2f
                    val dy = midY - twoFingerLastY
                    if (abs(dy) >= dp(12)) {
                        s.sendMouseWheel(if (dy > 0) -120 else 120)
                        twoFingerLastY = midY
                    }
                } else if (maxPointerCount == 1) {
                    val dx = (ev.x - lastTouchX) * (captureWidth.toFloat() / w) * 1.35f
                    val dy = (ev.y - lastTouchY) * (captureHeight.toFloat() / h) * 1.35f
                    lastTouchX = ev.x
                    lastTouchY = ev.y
                    cursorX = (cursorX + dx).coerceIn(0f, (captureWidth - 1).toFloat())
                    cursorY = (cursorY + dy).coerceIn(0f, (captureHeight - 1).toFloat())
                    s.sendMouseMove(cursorX.roundToInt(), cursorY.roundToInt())
                }
            }
            MotionEvent.ACTION_UP -> {
                val elapsed = System.currentTimeMillis() - downTimeMs
                val moved = abs(ev.x - downTouchX) + abs(ev.y - downTouchY)
                if (elapsed < 240 && moved < dp(16)) {
                    if (maxPointerCount >= 2) {
                        s.sendMouseButton(3, true)
                        s.sendMouseButton(3, false)
                    } else {
                        s.sendMouseButton(1, true)
                        s.sendMouseButton(1, false)
                    }
                }
            }
        }
        return true
    }

    private fun sendLocalClipboard() {
        val cb = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        val text = cb?.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString().orEmpty()
        if (text.isEmpty()) {
            Toast.makeText(this, "手机剪贴板为空", Toast.LENGTH_SHORT).show()
            return
        }
        session?.sendClipboard(text)
        Toast.makeText(this, "已发送剪贴板到电脑", Toast.LENGTH_SHORT).show()
    }

    private fun uploadSelectedFile(uri: Uri) {
        var fileName = "android_file.bin"
        var fileSize = 0L
        contentResolver.query(uri, null, null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) {
                val nameIdx = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                val sizeIdx = cursor.getColumnIndex(OpenableColumns.SIZE)
                if (nameIdx >= 0) fileName = cursor.getString(nameIdx) ?: fileName
                if (sizeIdx >= 0) fileSize = cursor.getLong(sizeIdx)
            }
        }
        statusText.text = "上传中 0%"
        session?.sendFile(
            fileName = fileName,
            totalSize = fileSize,
            streamProvider = { contentResolver.openInputStream(uri) },
            onProgress = { pct ->
                runOnUiThread { statusText.text = "上传中 $pct%" }
            }
        )
    }

    private fun showKeyboardDialog() {
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(16), dp(12), dp(16), dp(8))
        }

        val input = EditText(this).apply {
            hint = "输入英文或粘贴文本（点“粘贴到电脑”可发中文）"
        }
        box.addView(input)

        val quickRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            setPadding(0, dp(10), 0, 0)
        }
        val keys = listOf(
            "Esc" to 0x01000000,
            "Enter" to 0x01000004,
            "退格" to 0x01000003,
            "Win" to 0x01000022
        )
        for ((label, qtKey) in keys) {
            quickRow.addView(toolBtn(label) {
                session?.sendKey(qtKey, true)
                session?.sendKey(qtKey, false)
            }, toolBtnParams())
        }
        box.addView(quickRow)

        AlertDialog.Builder(this)
            .setTitle("键盘与快捷输入")
            .setView(box)
            .setPositiveButton("通过剪贴板粘贴") { _, _ ->
                val text = input.text.toString()
                if (text.isNotEmpty()) {
                    session?.sendClipboard(text)
                    // 触发 Ctrl+V
                    session?.sendKey(0x01000021, true)
                    session?.sendKey('V'.code, true)
                    session?.sendKey('V'.code, false)
                    session?.sendKey(0x01000021, false)
                }
            }
            .setNeutralButton("逐字键入ASCII") { _, _ ->
                for (ch in input.text.toString()) {
                    val code = ch.uppercaseChar().code
                    if (code in 0x20..0x7E) {
                        session?.sendKey(code, true)
                        session?.sendKey(code, false)
                    }
                }
            }
            .setNegativeButton("关闭", null)
            .show()
    }

    private fun toolBtn(
        text: String,
        bgHex: String = "#2A2A2E",
        textHex: String = "#F5F5F7",
        onClick: () -> Unit
    ): Button {
        return Button(this).apply {
            this.text = text
            isAllCaps = false
            textSize = 12f
            typeface = NativeTokens.Type.medium
            setTextColor(Color.parseColor(textHex))
            minimumHeight = 0
            minHeight = 0
            minimumWidth = 0
            minWidth = 0
            setPadding(dp(12), dp(6), dp(12), dp(6))
            background = GradientDrawable().apply {
                setColor(Color.parseColor(bgHex))
                cornerRadius = dp(999).toFloat()
            }
            setOnClickListener { onClick() }
        }
    }

    private fun toolBtnParams(): LinearLayout.LayoutParams {
        return LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            leftMargin = dp(6)
        }
    }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density).toInt()
}
