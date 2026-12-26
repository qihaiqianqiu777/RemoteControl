package com.remotecontrol.android

import android.app.DownloadManager
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.net.Uri
import android.os.Bundle
import android.os.Environment
import android.provider.OpenableColumns
import android.text.TextUtils
import android.view.Gravity
import android.view.View
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import com.remotecontrol.android.ui.AtmosphereView
import com.remotecontrol.android.ui.NativeIconKind
import com.remotecontrol.android.ui.NativeLineIconDrawable
import com.remotecontrol.android.ui.NativePalette
import com.remotecontrol.android.ui.NativeTokens
import com.remotecontrol.android.ui.NativeUi
import org.json.JSONArray
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

data class DropSharedFile(
    val id: Long,
    val name: String,
    val size: Long
)

/**
 * Native in-app LAN file & clipboard transfer screen talking directly to MobileDropServer.
 * Scanning a desktop "手机互传" QR code opens this screen natively instead of jumping to a browser.
 */
class MobileDropActivity : AppCompatActivity() {

    private lateinit var palette: NativePalette
    private lateinit var baseUrl: String
    private lateinit var token: String
    private lateinit var rawUrl: String

    private lateinit var statusSubText: TextView
    private lateinit var textInput: EditText
    private lateinit var fileListContainer: LinearLayout
    private lateinit var fileCountNote: TextView

    private val filePicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            uploadFileToPc(uri)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        AppLogger.init(this)
        palette = NativeTokens.palette(this)
        NativeUi.setupEdgeToEdge(this, palette)

        rawUrl = intent.getStringExtra("drop_url")?.trim().orEmpty()
        val parsed = Uri.parse(rawUrl)
        val scheme = parsed.scheme ?: "http"
        val host = parsed.host.orEmpty()
        val port = parsed.port
        token = parsed.getQueryParameter("t").orEmpty()
        baseUrl = if (port > 0) "$scheme://$host:$port" else "$scheme://$host"

        if (host.isEmpty() || token.isEmpty()) {
            AppLogger.w("Drop", "互传链接无效: $rawUrl")
            Toast.makeText(this, "互传链接缺少主机或令牌", Toast.LENGTH_SHORT).show()
            finish()
            return
        }
        AppLogger.i("Drop", "打开原生手机互传: $baseUrl")

        val root = FrameLayout(this)
        root.addView(
            AtmosphereView(this, AtmosphereView.Mode.QUIET),
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )

        val scroll = ScrollView(this).apply {
            isFillViewport = true
            isVerticalScrollBarEnabled = false
        }
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            val padH = NativeUi.dp(this@MobileDropActivity, NativeTokens.Space.PAGE_LIST)
            setPadding(padH, NativeUi.dp(this@MobileDropActivity, 12), padH, NativeUi.dp(this@MobileDropActivity, 108))
        }
        scroll.addView(content)
        root.addView(
            scroll,
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )

        // Top floating toolbar circles
        val topBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val backCircle = NativeUi.createToolbarCircle(this, palette, NativeIconKind.BACK, "返回") { finish() }
        val refreshCircle = NativeUi.createToolbarCircle(this, palette, NativeIconKind.REFRESH, "刷新文件列表") {
            fetchSharedFiles()
        }
        val browserCircle = NativeUi.createToolbarCircle(this, palette, NativeIconKind.BROWSER, "在浏览器打开") {
            try {
                startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(rawUrl)))
            } catch (_: Exception) {
                Toast.makeText(this, "无法打开浏览器", Toast.LENGTH_SHORT).show()
            }
        }
        topBar.addView(backCircle)
        topBar.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
        topBar.addView(browserCircle, LinearLayout.LayoutParams(NativeUi.dp(this, 44), NativeUi.dp(this, 44)).apply {
            rightMargin = NativeUi.dp(this@MobileDropActivity, 10)
        })
        topBar.addView(refreshCircle)
        content.addView(topBar, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MobileDropActivity, 14)
        })

        // Large title
        val largeTitle = TextView(this).apply {
            text = "手机互传"
            setTextColor(palette.ink)
            textSize = NativeTokens.Type.LARGE_TITLE
            typeface = NativeTokens.Type.bold
        }
        statusSubText = TextView(this).apply {
            text = "已直连 $host${if (port > 0) ":$port" else ""} · 原生局域网通道"
            setTextColor(palette.ink2)
            textSize = NativeTokens.Type.SUBLINE
            typeface = NativeTokens.Type.regular
            fontFeatureSettings = "tnum"
        }
        content.addView(largeTitle)
        content.addView(statusSubText, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            topMargin = NativeUi.dp(this@MobileDropActivity, 4)
            bottomMargin = NativeUi.dp(this@MobileDropActivity, 18)
        })

        // Quick actions row (Send clipboard / Pull PC clipboard / Refresh)
        val quickRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
        }
        val tileSendClip = NativeUi.createQuickActionTile(this, palette, NativeIconKind.UPLOAD, "发剪贴板", amberIcon = true) {
            sendClipboardToPc()
        }
        val tilePullClip = NativeUi.createQuickActionTile(this, palette, NativeIconKind.CLIPBOARD, "取电脑剪贴板") {
            pullClipboardFromPc()
        }
        val tileSendFile = NativeUi.createQuickActionTile(this, palette, NativeIconKind.FILE, "传文件") {
            filePicker.launch(arrayOf("*/*"))
        }
        val gap = NativeUi.dp(this, 12)
        quickRow.addView(tileSendClip, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { rightMargin = gap })
        quickRow.addView(tilePullClip, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { rightMargin = gap })
        quickRow.addView(tileSendFile, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        content.addView(quickRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MobileDropActivity, 18)
        })

        // Text / message panel
        content.addView(NativeUi.createSectionLabel(this, palette, "发送文本到电脑"))
        val textPanel = NativeUi.createGlassPanel(this, palette, NativeTokens.Radius.PANEL)
        textPanel.setPadding(
            NativeUi.dp(this, NativeTokens.Space.PANEL_PAD_H),
            NativeUi.dp(this, 10),
            NativeUi.dp(this, NativeTokens.Space.PANEL_PAD_H),
            NativeUi.dp(this, 12)
        )
        textInput = EditText(this).apply {
            hint = "输入链接、验证码或笔记，点发送同步到电脑剪贴板"
            setTextColor(palette.ink)
            setHintTextColor(palette.ink3)
            textSize = NativeTokens.Type.ROW_TITLE
            typeface = NativeTokens.Type.regular
            background = null
            minLines = 2
            maxLines = 5
            gravity = Gravity.TOP or Gravity.START
            setPadding(0, NativeUi.dp(this@MobileDropActivity, 6), 0, NativeUi.dp(this@MobileDropActivity, 8))
        }
        textPanel.addView(textInput)
        textPanel.addView(NativeUi.createHairline(this, palette, insetStartDp = 0))

        val sendTextRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = NativeUi.dp(this@MobileDropActivity, 48)
            isClickable = true
            isFocusable = true
            NativeUi.applyPressFeedback(this)
            setOnClickListener {
                val txt = textInput.text.toString()
                if (txt.isEmpty()) {
                    Toast.makeText(this@MobileDropActivity, "请先输入要发送的文本", Toast.LENGTH_SHORT).show()
                } else {
                    postTextToPc(txt)
                }
            }
        }
        val sendLabel = TextView(this).apply {
            text = "发送到电脑剪贴板"
            setTextColor(palette.tint)
            textSize = NativeTokens.Type.ROW_TITLE
            typeface = NativeTokens.Type.semibold
        }
        val sendChevron = ImageView(this).apply {
            setImageDrawable(NativeLineIconDrawable(this@MobileDropActivity, NativeIconKind.CHEVRON, palette.ink3, sizeDp = 15))
        }
        sendTextRow.addView(sendLabel, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        sendTextRow.addView(sendChevron, LinearLayout.LayoutParams(NativeUi.dp(this, 15), NativeUi.dp(this, 15)))
        textPanel.addView(sendTextRow)
        content.addView(textPanel, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MobileDropActivity, 18)
        })

        // PC Shared Files panel
        val filesHeader = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(NativeUi.dp(this@MobileDropActivity, 14), 0, NativeUi.dp(this@MobileDropActivity, 14), NativeUi.dp(this@MobileDropActivity, 8))
        }
        val filesLabel = TextView(this).apply {
            text = "电脑共享的文件"
            setTextColor(palette.ink2)
            textSize = NativeTokens.Type.LABEL
            typeface = NativeTokens.Type.semibold
        }
        fileCountNote = TextView(this).apply {
            text = "加载中..."
            setTextColor(palette.ink2)
            textSize = NativeTokens.Type.CAPTION
            fontFeatureSettings = "tnum"
        }
        filesHeader.addView(filesLabel, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        filesHeader.addView(fileCountNote)
        content.addView(filesHeader)

        val filesPanel = NativeUi.createGlassPanel(this, palette, NativeTokens.Radius.PANEL)
        filesPanel.setPadding(0, NativeUi.dp(this, 4), 0, NativeUi.dp(this, 4))
        fileListContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        filesPanel.addView(fileListContainer)
        content.addView(filesPanel)

        // Pinned bottom primary glow capsule button
        val bottomBtn = NativeUi.createPrimaryCapsuleButton(
            this,
            palette,
            "选择文件发送到电脑",
            NativeIconKind.UPLOAD
        ) {
            filePicker.launch(arrayOf("*/*"))
        }
        val bottomBtnLp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            NativeUi.dp(this, NativeTokens.Space.PRIMARY_BUTTON_HEIGHT),
            Gravity.BOTTOM
        ).apply {
            leftMargin = NativeUi.dp(this@MobileDropActivity, NativeTokens.Space.PAGE_HERO)
            rightMargin = NativeUi.dp(this@MobileDropActivity, NativeTokens.Space.PAGE_HERO)
            bottomMargin = NativeUi.dp(this@MobileDropActivity, 24)
        }
        root.addView(bottomBtn, bottomBtnLp)

        NativeUi.applySystemBarInsets(root) { topInset, bottomInset ->
            val padH = NativeUi.dp(this, NativeTokens.Space.PAGE_LIST)
            content.setPadding(
                padH,
                topInset + NativeUi.dp(this, 10),
                padH,
                bottomInset + NativeUi.dp(this, 96)
            )
            (bottomBtn.layoutParams as FrameLayout.LayoutParams).bottomMargin =
                bottomInset + NativeUi.dp(this, 18)
            bottomBtn.requestLayout()
        }

        setContentView(root)
        fetchSharedFiles()
    }

    private fun fetchSharedFiles() {
        fileCountNote.text = "刷新中..."
        Thread {
            try {
                val url = "$baseUrl/api/files?t=${URLEncoder.encode(token, "UTF-8")}"
                val conn = (URL(url).openConnection() as HttpURLConnection).apply {
                    requestMethod = "GET"
                    connectTimeout = 5000
                    readTimeout = 8000
                }
                val code = conn.responseCode
                val body = BufferedReader(InputStreamReader(
                    if (code in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream),
                    Charsets.UTF_8
                )).use { it.readText() }
                conn.disconnect()

                if (code != 200) {
                    runOnUiThread {
                        fileCountNote.text = "连接失败"
                        renderFiles(emptyList(), "无法读取文件列表（HTTP $code），请确认电脑端「手机互传」窗口处于打开状态。")
                    }
                    return@Thread
                }

                val arr = JSONArray(body)
                val list = mutableListOf<DropSharedFile>()
                for (i in 0 until arr.length()) {
                    val o = arr.getJSONObject(i)
                    list.add(
                        DropSharedFile(
                            id = o.optLong("id", 0L),
                            name = o.optString("name", "未命名文件"),
                            size = o.optLong("size", 0L)
                        )
                    )
                }
                runOnUiThread {
                    fileCountNote.text = "${list.size} 个文件"
                    renderFiles(list, null)
                }
            } catch (e: Exception) {
                runOnUiThread {
                    fileCountNote.text = "未连通"
                    renderFiles(emptyList(), "局域网连接失败：${e.message ?: "请确认手机与电脑在同一 Wi-Fi"}")
                }
            }
        }.start()
    }

    private fun renderFiles(files: List<DropSharedFile>, errorMsg: String?) {
        fileListContainer.removeAllViews()
        if (errorMsg != null) {
            val tv = TextView(this).apply {
                text = errorMsg
                setTextColor(palette.error)
                textSize = NativeTokens.Type.SUBLINE
                setPadding(NativeUi.dp(this@MobileDropActivity, 18), NativeUi.dp(this@MobileDropActivity, 16), NativeUi.dp(this@MobileDropActivity, 18), NativeUi.dp(this@MobileDropActivity, 16))
            }
            fileListContainer.addView(tv)
            return
        }
        if (files.isEmpty()) {
            val tv = TextView(this).apply {
                text = "电脑端暂未添加共享文件。在电脑「手机互传」窗口添加文件后点右上角刷新即可直接下载。"
                setTextColor(palette.ink2)
                textSize = NativeTokens.Type.SUBLINE
                setPadding(NativeUi.dp(this@MobileDropActivity, 18), NativeUi.dp(this@MobileDropActivity, 16), NativeUi.dp(this@MobileDropActivity, 18), NativeUi.dp(this@MobileDropActivity, 16))
            }
            fileListContainer.addView(tv)
            return
        }

        files.forEachIndexed { idx, f ->
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = NativeUi.dp(this@MobileDropActivity, NativeTokens.Space.ROW_TWO_LINE)
                setPadding(
                    NativeUi.dp(this@MobileDropActivity, NativeTokens.Space.PANEL_PAD_H),
                    NativeUi.dp(this@MobileDropActivity, 10),
                    NativeUi.dp(this@MobileDropActivity, NativeTokens.Space.PANEL_PAD_H),
                    NativeUi.dp(this@MobileDropActivity, 10)
                )
                isClickable = true
                isFocusable = true
                NativeUi.applyPressFeedback(this)
                setOnClickListener { downloadFileFromPc(f) }
            }

            val iconBox = FrameLayout(this).apply {
                layoutParams = LinearLayout.LayoutParams(NativeUi.dp(this@MobileDropActivity, 30), NativeUi.dp(this@MobileDropActivity, 30)).apply {
                    rightMargin = NativeUi.dp(this@MobileDropActivity, 12)
                }
                val iv = ImageView(this@MobileDropActivity).apply {
                    setImageDrawable(NativeLineIconDrawable(this@MobileDropActivity, NativeIconKind.DOWNLOAD, palette.ink2, sizeDp = 18))
                }
                addView(iv, FrameLayout.LayoutParams(NativeUi.dp(this@MobileDropActivity, 18), NativeUi.dp(this@MobileDropActivity, 18), Gravity.CENTER))
            }

            val textCol = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
            }
            val nameTv = TextView(this).apply {
                text = f.name
                setTextColor(palette.ink)
                textSize = NativeTokens.Type.ROW_TITLE
                typeface = NativeTokens.Type.regular
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.MIDDLE
            }
            val sizeTv = TextView(this).apply {
                text = formatBytes(f.size)
                setTextColor(palette.ink2)
                textSize = NativeTokens.Type.SUBLINE
                fontFeatureSettings = "tnum"
            }
            textCol.addView(nameTv)
            textCol.addView(sizeTv)

            val trailTv = TextView(this).apply {
                text = "下载"
                setTextColor(palette.ink2)
                textSize = NativeTokens.Type.SUBLINE
            }
            val chevron = ImageView(this).apply {
                setImageDrawable(NativeLineIconDrawable(this@MobileDropActivity, NativeIconKind.CHEVRON, palette.ink3, sizeDp = 14))
            }

            row.addView(iconBox)
            row.addView(textCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
            row.addView(trailTv, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                leftMargin = NativeUi.dp(this@MobileDropActivity, 10)
                rightMargin = NativeUi.dp(this@MobileDropActivity, 6)
            })
            row.addView(chevron, LinearLayout.LayoutParams(NativeUi.dp(this, 14), NativeUi.dp(this, 14)))

            fileListContainer.addView(row)
            if (idx < files.lastIndex) {
                fileListContainer.addView(NativeUi.createHairline(this, palette))
            }
        }
    }

    private fun downloadFileFromPc(file: DropSharedFile) {
        try {
            val dlUrl = "$baseUrl/api/download?t=${URLEncoder.encode(token, "UTF-8")}&id=${file.id}"
            val dm = getSystemService(Context.DOWNLOAD_SERVICE) as DownloadManager
            val req = DownloadManager.Request(Uri.parse(dlUrl)).apply {
                setTitle(file.name)
                setDescription("正在从电脑接收文件")
                setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED)
                setDestinationInExternalPublicDir(Environment.DIRECTORY_DOWNLOADS, file.name)
            }
            dm.enqueue(req)
            Toast.makeText(this, "已开始下载到系统「下载」目录：${file.name}", Toast.LENGTH_LONG).show()
        } catch (_: SecurityException) {
            val dlUrl = "$baseUrl/api/download?t=${URLEncoder.encode(token, "UTF-8")}&id=${file.id}"
            startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(dlUrl)))
        } catch (e: Exception) {
            Toast.makeText(this, "下载失败：${e.message}", Toast.LENGTH_LONG).show()
        }
    }

    private fun uploadFileToPc(uri: Uri) {
        val fileName = queryFileName(uri)
        statusSubText.text = "正在发送：$fileName..."
        Thread {
            try {
                val input = contentResolver.openInputStream(uri)
                    ?: throw IllegalStateException("无法读取所选文件")
                val bytes = input.use { it.readBytes() }
                val uploadUrl = "$baseUrl/api/upload?t=${URLEncoder.encode(token, "UTF-8")}&name=${URLEncoder.encode(fileName, "UTF-8")}"
                val conn = (URL(uploadUrl).openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    doOutput = true
                    connectTimeout = 8000
                    readTimeout = 30000
                    setFixedLengthStreamingMode(bytes.size)
                    setRequestProperty("Content-Type", "application/octet-stream")
                }
                conn.outputStream.use { it.write(bytes) }
                val code = conn.responseCode
                conn.disconnect()
                runOnUiThread {
                    if (code in 200..299) {
                        statusSubText.text = "已发送：$fileName（${formatBytes(bytes.size.toLong())}）"
                        Toast.makeText(this, "文件已发送到电脑：$fileName", Toast.LENGTH_SHORT).show()
                    } else {
                        statusSubText.text = "发送失败（HTTP $code）"
                        Toast.makeText(this, "上传失败：HTTP $code", Toast.LENGTH_LONG).show()
                    }
                }
            } catch (e: Exception) {
                runOnUiThread {
                    statusSubText.text = "发送失败"
                    Toast.makeText(this, "发送失败：${e.message}", Toast.LENGTH_LONG).show()
                }
            }
        }.start()
    }

    private fun sendClipboardToPc() {
        val cb = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        val txt = cb?.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString().orEmpty()
        if (txt.isEmpty()) {
            Toast.makeText(this, "手机剪贴板为空", Toast.LENGTH_SHORT).show()
            return
        }
        postTextToPc(txt)
    }

    private fun postTextToPc(text: String) {
        Thread {
            try {
                val url = "$baseUrl/api/text?t=${URLEncoder.encode(token, "UTF-8")}"
                val payload = text.toByteArray(Charsets.UTF_8)
                val conn = (URL(url).openConnection() as HttpURLConnection).apply {
                    requestMethod = "POST"
                    doOutput = true
                    connectTimeout = 5000
                    readTimeout = 8000
                    setFixedLengthStreamingMode(payload.size)
                    setRequestProperty("Content-Type", "text/plain; charset=utf-8")
                }
                conn.outputStream.use { it.write(payload) }
                val code = conn.responseCode
                conn.disconnect()
                runOnUiThread {
                    if (code in 200..299) {
                        textInput.setText("")
                        Toast.makeText(this, "已同步到电脑剪贴板", Toast.LENGTH_SHORT).show()
                    } else {
                        Toast.makeText(this, "发送失败：HTTP $code", Toast.LENGTH_SHORT).show()
                    }
                }
            } catch (e: Exception) {
                runOnUiThread {
                    Toast.makeText(this, "发送失败：${e.message}", Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }

    private fun pullClipboardFromPc() {
        Thread {
            try {
                val url = "$baseUrl/api/text?t=${URLEncoder.encode(token, "UTF-8")}"
                val conn = (URL(url).openConnection() as HttpURLConnection).apply {
                    requestMethod = "GET"
                    connectTimeout = 5000
                    readTimeout = 8000
                }
                val code = conn.responseCode
                val body = BufferedReader(InputStreamReader(conn.inputStream, Charsets.UTF_8)).use { it.readText() }
                conn.disconnect()
                runOnUiThread {
                    if (code == 200 && body.isNotEmpty()) {
                        val cb = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                        cb?.setPrimaryClip(ClipData.newPlainText("RemoteControl", body))
                        textInput.setText(body)
                        Toast.makeText(this, "已复制电脑剪贴板内容", Toast.LENGTH_SHORT).show()
                    } else if (code == 200) {
                        Toast.makeText(this, "电脑剪贴板为空", Toast.LENGTH_SHORT).show()
                    } else {
                        Toast.makeText(this, "获取失败：HTTP $code", Toast.LENGTH_SHORT).show()
                    }
                }
            } catch (e: Exception) {
                runOnUiThread {
                    Toast.makeText(this, "获取失败：${e.message}", Toast.LENGTH_SHORT).show()
                }
            }
        }.start()
    }

    private fun queryFileName(uri: Uri): String {
        contentResolver.query(uri, null, null, null, null)?.use { c ->
            val idx = c.getColumnIndex(OpenableColumns.DISPLAY_NAME)
            if (idx >= 0 && c.moveToFirst()) {
                val n = c.getString(idx)
                if (!n.isNullOrBlank()) return n
            }
        }
        return "mobile_${System.currentTimeMillis()}.bin"
    }

    private fun formatBytes(bytes: Long): String {
        if (bytes < 1024L) return "$bytes B"
        val kb = bytes / 1024.0
        if (kb < 1024.0) return String.format("%.1f KB", kb)
        val mb = kb / 1024.0
        if (mb < 1024.0) return String.format("%.2f MB", mb)
        return String.format("%.2f GB", mb / 1024.0)
    }
}
