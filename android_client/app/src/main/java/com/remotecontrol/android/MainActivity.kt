package com.remotecontrol.android

import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity

class MainActivity : AppCompatActivity() {
    private var useRelay = false

    private lateinit var directBtn: Button
    private lateinit var relayBtn: Button
    private lateinit var hostLabel: TextView
    private lateinit var hostEdit: EditText
    private lateinit var portEdit: EditText
    private lateinit var roomLabel: TextView
    private lateinit var roomEdit: EditText
    private lateinit var secretEdit: EditText

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        val prefs = getSharedPreferences("rc_prefs", MODE_PRIVATE)
        useRelay = prefs.getBoolean("use_relay", false)

        val scroll = ScrollView(this).apply {
            setBackgroundColor(Color.parseColor("#0F141E"))
            isFillViewport = true
        }

        val root = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(28), dp(20), dp(28))
        }
        scroll.addView(root)

        // 顶部品牌区
        val title = TextView(this).apply {
            text = "RemoteControl"
            setTextColor(Color.parseColor("#F8FAFC"))
            textSize = 26f
            setTypeface(null, Typeface.BOLD)
        }
        val subtitle = TextView(this).apply {
            text = "安卓远程控制电脑 · 硬件解码 · 文件与剪贴板互传"
            setTextColor(Color.parseColor("#94A3B8"))
            textSize = 13f
            setPadding(0, dp(4), 0, dp(20))
        }
        root.addView(title)
        root.addView(subtitle)

        // 主表单卡片
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundedBg("#181F2C", "#2D384D", 16)
            setPadding(dp(18), dp(18), dp(18), dp(18))
        }

        // 直连 / 中继 切换条
        val segBar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            background = roundedBg("#101622", "#263147", 12)
            setPadding(dp(4), dp(4), dp(4), dp(4))
        }
        directBtn = Button(this).apply {
            text = "局域网 / 直连"
            isAllCaps = false
            textSize = 14f
            setOnClickListener { setMode(false) }
        }
        relayBtn = Button(this).apply {
            text = "跨网中继"
            isAllCaps = false
            textSize = 14f
            setOnClickListener { setMode(true) }
        }
        segBar.addView(directBtn, LinearLayout.LayoutParams(0, dp(42), 1f))
        segBar.addView(relayBtn, LinearLayout.LayoutParams(0, dp(42), 1f))
        card.addView(segBar, marginParams(bottom = 16))

        hostLabel = fieldLabel("电脑局域网 IP / 域名")
        hostEdit = styledInput(prefs.getString("host", "192.168.1.100") ?: "", "例如 192.168.1.100")
        card.addView(hostLabel)
        card.addView(hostEdit, marginParams(top = 6, bottom = 12))

        val portLabel = fieldLabel("端口")
        portEdit = styledInput(prefs.getString("port", "9999") ?: "9999", "默认 9999").apply {
            inputType = InputType.TYPE_CLASS_NUMBER
        }
        card.addView(portLabel)
        card.addView(portEdit, marginParams(top = 6, bottom = 12))

        roomLabel = fieldLabel("中继房间名")
        roomEdit = styledInput(prefs.getString("room", "") ?: "", "与被控端 --room 一致")
        card.addView(roomLabel)
        card.addView(roomEdit, marginParams(top = 6, bottom = 12))

        val secretLabel = fieldLabel("共享密钥")
        secretEdit = styledInput("", "与电脑端 RemoteServer 一致").apply {
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
        }
        card.addView(secretLabel)
        card.addView(secretEdit, marginParams(top = 6, bottom = 18))

        val connectBtn = Button(this).apply {
            text = "连接电脑桌面"
            isAllCaps = false
            setTextColor(Color.WHITE)
            textSize = 16f
            setTypeface(null, Typeface.BOLD)
            background = roundedBg("#2563EB", null, 12)
            setOnClickListener { launchSession() }
        }
        card.addView(connectBtn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(50)))
        root.addView(card, marginParams(bottom = 16))

        // 操作提示卡片
        val tipsCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundedBg("#141B27", "#243046", 14)
            setPadding(dp(16), dp(14), dp(16), dp(14))
        }
        val tipsTitle = TextView(this).apply {
            text = "手势与互传说明"
            setTextColor(Color.parseColor("#E2E8F0"))
            textSize = 14f
            setTypeface(null, Typeface.BOLD)
        }
        val tipsBody = TextView(this).apply {
            text = "• 触控板模式（默认）：单指滑动移鼠标、单指轻点左键、双指轻点右键、双指上下滚动滚轮。\n" +
                "• 直触模式：可在顶部工具栏一键切换，指哪点哪。\n" +
                "• 文件与剪贴板：连上电脑后，点顶部「传文件」或「剪贴板」即可直传到电脑的 RemoteControl_Received 目录。"
            setTextColor(Color.parseColor("#94A3B8"))
            textSize = 12.5f
            setLineSpacing(dp(4).toFloat(), 1f)
            setPadding(0, dp(6), 0, 0)
        }
        tipsCard.addView(tipsTitle)
        tipsCard.addView(tipsBody)
        root.addView(tipsCard)

        setContentView(scroll)
        setMode(useRelay)
    }

    private fun setMode(relay: Boolean) {
        useRelay = relay
        directBtn.background = roundedBg(if (!relay) "#2563EB" else "#00000000", null, 9)
        directBtn.setTextColor(Color.parseColor(if (!relay) "#FFFFFF" else "#94A3B8"))
        relayBtn.background = roundedBg(if (relay) "#2563EB" else "#00000000", null, 9)
        relayBtn.setTextColor(Color.parseColor(if (relay) "#FFFFFF" else "#94A3B8"))

        hostLabel.text = if (relay) "中继服务器地址" else "电脑局域网 IP / 域名"
        roomLabel.visibility = if (relay) View.VISIBLE else View.GONE
        roomEdit.visibility = if (relay) View.VISIBLE else View.GONE
    }

    private fun launchSession() {
        val host = hostEdit.text.toString().trim()
        val port = portEdit.text.toString().trim().toIntOrNull() ?: 0
        val room = roomEdit.text.toString().trim()
        val secret = secretEdit.text.toString()

        if (host.isEmpty()) {
            Toast.makeText(this, "请填写主机或中继地址", Toast.LENGTH_SHORT).show()
            return
        }
        if (port !in 1..65535) {
            Toast.makeText(this, "请输入有效端口号 (1-65535)", Toast.LENGTH_SHORT).show()
            return
        }
        if (useRelay && room.isEmpty()) {
            Toast.makeText(this, "中继模式需要填写房间名", Toast.LENGTH_SHORT).show()
            return
        }
        if (secret.isEmpty()) {
            Toast.makeText(this, "请填写共享密钥", Toast.LENGTH_SHORT).show()
            return
        }

        getSharedPreferences("rc_prefs", MODE_PRIVATE).edit()
            .putBoolean("use_relay", useRelay)
            .putString("host", host)
            .putString("port", port.toString())
            .putString("room", room)
            .apply()

        val intent = Intent(this, RemoteSessionActivity::class.java).apply {
            putExtra("use_relay", useRelay)
            putExtra("host", host)
            putExtra("port", port)
            putExtra("room", room)
            putExtra("secret", secret)
        }
        startActivity(intent)
    }

    private fun fieldLabel(text: String): TextView = TextView(this).apply {
        this.text = text
        setTextColor(Color.parseColor("#CBD5E1"))
        textSize = 13f
        setTypeface(null, Typeface.BOLD)
    }

    private fun styledInput(initial: String, hintText: String): EditText = EditText(this).apply {
        setText(initial)
        hint = hintText
        setTextColor(Color.parseColor("#F8FAFC"))
        setHintTextColor(Color.parseColor("#64748B"))
        textSize = 15f
        background = roundedBg("#101622", "#2D384D", 10)
        setPadding(dp(12), dp(11), dp(12), dp(11))
        isSingleLine = true
    }

    private fun roundedBg(fillHex: String, strokeHex: String?, radiusDp: Int): GradientDrawable {
        return GradientDrawable().apply {
            setColor(Color.parseColor(fillHex))
            cornerRadius = dp(radiusDp).toFloat()
            if (strokeHex != null) {
                setStroke(dp(1), Color.parseColor(strokeHex))
            }
        }
    }

    private fun marginParams(top: Int = 0, bottom: Int = 0): LinearLayout.LayoutParams {
        return LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            topMargin = dp(top)
            bottomMargin = dp(bottom)
        }
    }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density).toInt()
}
