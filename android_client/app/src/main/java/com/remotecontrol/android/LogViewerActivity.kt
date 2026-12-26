package com.remotecontrol.android

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import com.remotecontrol.android.ui.AtmosphereView
import com.remotecontrol.android.ui.NativeIconKind
import com.remotecontrol.android.ui.NativePalette
import com.remotecontrol.android.ui.NativeTokens
import com.remotecontrol.android.ui.NativeUi
import java.util.Locale

/**
 * Native-styled in-app runtime log viewer for Android.
 * Lets users inspect connection diagnostics, filter warnings/errors, copy, or share logs in one tap.
 */
class LogViewerActivity : AppCompatActivity() {

    private lateinit var palette: NativePalette
    private var errorsOnly = false

    private lateinit var summarySubText: TextView
    private lateinit var segAllBtn: TextView
    private lateinit var segErrBtn: TextView
    private lateinit var logListContainer: LinearLayout
    private lateinit var scrollView: ScrollView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        AppLogger.init(this)
        palette = NativeTokens.palette(this)
        NativeUi.setupEdgeToEdge(this, palette)

        val root = FrameLayout(this)
        root.addView(
            AtmosphereView(this, AtmosphereView.Mode.QUIET),
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )

        scrollView = ScrollView(this).apply {
            isFillViewport = true
            isVerticalScrollBarEnabled = false
        }
        val content = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        scrollView.addView(content)
        root.addView(
            scrollView,
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )

        // Top floating glass toolbar
        val topBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val backCircle = NativeUi.createToolbarCircle(this, palette, NativeIconKind.BACK, "返回") {
            finish()
        }
        val refreshCircle = NativeUi.createToolbarCircle(this, palette, NativeIconKind.REFRESH, "刷新日志") {
            renderLogs()
            Toast.makeText(this, "已刷新日志", Toast.LENGTH_SHORT).show()
        }
        val clearCircle = NativeUi.createToolbarCircle(this, palette, NativeIconKind.CLOSE, "清空日志") {
            AlertDialog.Builder(this)
                .setTitle("清空运行日志")
                .setMessage("确定清空本地保存的所有运行日志吗？")
                .setPositiveButton("清空") { _, _ ->
                    AppLogger.clear()
                    AppLogger.i("Log", "用户手动清空了日志")
                    renderLogs()
                }
                .setNegativeButton("取消", null)
                .show()
        }
        topBar.addView(backCircle)
        topBar.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
        topBar.addView(refreshCircle, LinearLayout.LayoutParams(NativeUi.dp(this, 44), NativeUi.dp(this, 44)).apply {
            rightMargin = NativeUi.dp(this@LogViewerActivity, 10)
        })
        topBar.addView(clearCircle)
        content.addView(topBar, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@LogViewerActivity, 12)
        })

        // 34sp bold large title
        val largeTitle = TextView(this).apply {
            text = "运行日志"
            setTextColor(palette.ink)
            textSize = NativeTokens.Type.LARGE_TITLE
            typeface = NativeTokens.Type.bold
        }
        summarySubText = TextView(this).apply {
            setTextColor(palette.ink2)
            textSize = NativeTokens.Type.SUBLINE
            typeface = NativeTokens.Type.regular
            fontFeatureSettings = "tnum"
        }
        content.addView(largeTitle)
        content.addView(summarySubText, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            topMargin = NativeUi.dp(this@LogViewerActivity, 4)
            bottomMargin = NativeUi.dp(this@LogViewerActivity, 16)
        })

        // Native segmented filter (全部 / 警告与错误)
        val segTrack = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            background = GradientDrawable().apply {
                setColor(palette.well)
                cornerRadius = NativeUi.dpF(this@LogViewerActivity, 999f)
            }
            val p = NativeUi.dp(this@LogViewerActivity, 3)
            setPadding(p, p, p, p)
        }
        segAllBtn = buildSegmentButton("全部日志") {
            errorsOnly = false
            updateSegments()
            renderLogs()
        }
        segErrBtn = buildSegmentButton("仅异常 / 警告") {
            errorsOnly = true
            updateSegments()
            renderLogs()
        }
        segTrack.addView(segAllBtn, LinearLayout.LayoutParams(0, NativeUi.dp(this, 36), 1f))
        segTrack.addView(segErrBtn, LinearLayout.LayoutParams(0, NativeUi.dp(this, 36), 1f))
        content.addView(segTrack, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@LogViewerActivity, 16)
        })

        // 26dp glass panel for log rows
        val logPanel = NativeUi.createGlassPanel(this, palette, NativeTokens.Radius.PANEL)
        logPanel.setPadding(0, NativeUi.dp(this, 6), 0, NativeUi.dp(this, 6))
        logListContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        logPanel.addView(logListContainer)
        content.addView(logPanel)

        // Bottom pinned action bar: Copy + Primary Glow Share
        val bottomBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val copyBtn = TextView(this).apply {
            text = "复制日志"
            setTextColor(palette.ink)
            textSize = 15f
            typeface = NativeTokens.Type.semibold
            gravity = Gravity.CENTER
            background = NativeUi.glassDrawable(this@LogViewerActivity, palette, NativeTokens.Radius.FULL, clear = false)
            elevation = NativeUi.dpF(this@LogViewerActivity, 4f)
            isClickable = true
            isFocusable = true
            NativeUi.applyPressFeedback(this)
            setOnClickListener { copyLogs() }
        }
        val shareBtn = NativeUi.createPrimaryCapsuleButton(this, palette, "分享日志") {
            shareLogs()
        }
        bottomBar.addView(copyBtn, LinearLayout.LayoutParams(0, NativeUi.dp(this, 50), 1f).apply {
            rightMargin = NativeUi.dp(this@LogViewerActivity, 12)
        })
        bottomBar.addView(shareBtn, LinearLayout.LayoutParams(0, NativeUi.dp(this, 50), 1.35f))

        val bottomLp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.BOTTOM
        ).apply {
            leftMargin = NativeUi.dp(this@LogViewerActivity, NativeTokens.Space.PAGE_LIST)
            rightMargin = NativeUi.dp(this@LogViewerActivity, NativeTokens.Space.PAGE_LIST)
            bottomMargin = NativeUi.dp(this@LogViewerActivity, 16)
        }
        root.addView(bottomBar, bottomLp)

        NativeUi.applySystemBarInsets(root) { topInset, bottomInset ->
            val padH = NativeUi.dp(this, NativeTokens.Space.PAGE_LIST)
            content.setPadding(padH, topInset + NativeUi.dp(this, 10), padH, bottomInset + NativeUi.dp(this, 96))
            (bottomBar.layoutParams as FrameLayout.LayoutParams).bottomMargin = bottomInset + NativeUi.dp(this, 16)
            bottomBar.requestLayout()
        }

        setContentView(root)
        updateSegments()
        renderLogs()
    }

    private fun buildSegmentButton(label: String, onClick: () -> Unit): TextView {
        return TextView(this).apply {
            text = label
            textSize = 14f
            gravity = Gravity.CENTER
            isClickable = true
            isFocusable = true
            setOnClickListener { onClick() }
        }
    }

    private fun updateSegments() {
        val activeBg = GradientDrawable().apply {
            setColor(if (palette.isDark) Color.parseColor("#3A3A3E") else Color.WHITE)
            cornerRadius = NativeUi.dpF(this@LogViewerActivity, 999f)
        }
        segAllBtn.background = if (!errorsOnly) activeBg else null
        segAllBtn.setTextColor(if (!errorsOnly) palette.ink else palette.ink2)
        segAllBtn.typeface = if (!errorsOnly) NativeTokens.Type.semibold else NativeTokens.Type.medium

        val activeBg2 = GradientDrawable().apply {
            setColor(if (palette.isDark) Color.parseColor("#3A3A3E") else Color.WHITE)
            cornerRadius = NativeUi.dpF(this@LogViewerActivity, 999f)
        }
        segErrBtn.background = if (errorsOnly) activeBg2 else null
        segErrBtn.setTextColor(if (errorsOnly) palette.ink else palette.ink2)
        segErrBtn.typeface = if (errorsOnly) NativeTokens.Type.semibold else NativeTokens.Type.medium
    }

    private fun renderLogs() {
        val all = AppLogger.getEntries(false)
        val shown = AppLogger.getEntries(errorsOnly).asReversed() // 最新日志在最上方，方便排查
        val errCount = AppLogger.countErrors()
        val kb = AppLogger.fileSizeBytes() / 1024.0
        summarySubText.text = String.format(
            Locale.US,
            "共 %d 条 · 错误 %d 条 · 本地 %.1f KB（敏感密码已自动脱敏）",
            all.size,
            errCount,
            kb
        )

        logListContainer.removeAllViews()
        if (shown.isEmpty()) {
            val empty = TextView(this).apply {
                text = if (errorsOnly) "当前没有警告或错误记录" else "暂无运行日志"
                setTextColor(palette.ink2)
                textSize = NativeTokens.Type.SUBLINE
                gravity = Gravity.CENTER
                val p = NativeUi.dp(this@LogViewerActivity, 28)
                setPadding(p, p, p, p)
            }
            logListContainer.addView(empty)
            return
        }

        val padH = NativeUi.dp(this, NativeTokens.Space.PANEL_PAD_H)
        val padV = NativeUi.dp(this, 10)
        shown.forEachIndexed { idx, entry ->
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(padH, padV, padH, padV)
            }

            val metaRow = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
            }
            val badgeColor = when (entry.level) {
                LogLevel.ERROR -> palette.error
                LogLevel.WARN -> palette.tint
                LogLevel.INFO -> palette.ink2
            }
            val levelText = TextView(this).apply {
                text = entry.level.tag
                setTextColor(badgeColor)
                textSize = 11f
                typeface = NativeTokens.Type.bold
            }
            val modText = TextView(this).apply {
                text = " · ${entry.module}"
                setTextColor(palette.ink2)
                textSize = 11.5f
                typeface = NativeTokens.Type.medium
            }
            val timeText = TextView(this).apply {
                text = entry.timestamp
                setTextColor(palette.ink3)
                textSize = 11f
                typeface = Typeface.MONOSPACE
                fontFeatureSettings = "tnum"
            }
            metaRow.addView(levelText)
            metaRow.addView(modText)
            metaRow.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
            metaRow.addView(timeText)

            val msgText = TextView(this).apply {
                text = entry.message
                setTextColor(if (entry.level == LogLevel.ERROR) palette.error else palette.ink)
                textSize = 13f
                typeface = NativeTokens.Type.regular
                setLineSpacing(NativeUi.dpF(this@LogViewerActivity, 2f), 1.0f)
                setTextIsSelectable(true)
            }
            row.addView(metaRow)
            row.addView(msgText, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply {
                topMargin = NativeUi.dp(this@LogViewerActivity, 3)
            })
            logListContainer.addView(row)

            if (idx < shown.lastIndex) {
                logListContainer.addView(NativeUi.createHairline(this, palette, insetStartDp = 18))
            }
        }
    }

    private fun copyLogs() {
        val text = AppLogger.exportText(errorsOnly)
        val cm = getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
        cm.setPrimaryClip(ClipData.newPlainText("RemoteControl 日志", text))
        Toast.makeText(this, "已复制日志到剪贴板", Toast.LENGTH_SHORT).show()
    }

    private fun shareLogs() {
        val text = AppLogger.exportText(errorsOnly)
        val sendIntent = Intent(Intent.ACTION_SEND).apply {
            type = "text/plain"
            putExtra(Intent.EXTRA_SUBJECT, "RemoteControl Android 运行日志")
            putExtra(Intent.EXTRA_TEXT, text)
        }
        try {
            startActivity(Intent.createChooser(sendIntent, "分享运行日志"))
        } catch (_: Exception) {
            copyLogs()
        }
    }
}
