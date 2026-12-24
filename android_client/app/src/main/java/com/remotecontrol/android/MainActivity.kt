package com.remotecontrol.android

import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.text.InputType
import android.view.Gravity
import android.view.View
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AppCompatActivity
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import org.json.JSONArray
import org.json.JSONObject

data class SavedDevice(
    val alias: String,
    val useRelay: Boolean,
    val host: String,
    val port: Int,
    val room: String,
    val secret: String
) {
    fun uniqueKey(): String = "${if (useRelay) "R" else "D"}|$host|$port|$room"
    fun displayTitle(): String = alias.ifBlank { if (useRelay) "$host:$port / $room" else "$host:$port" }
}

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
    private lateinit var aliasEdit: EditText
    private lateinit var saveDeviceCheck: CheckBox
    private lateinit var deviceListContainer: LinearLayout

    private val qrScanner = registerForActivityResult(ScanContract()) { result ->
        val raw = result.contents?.trim()
        if (!raw.isNullOrEmpty()) {
            handlePairingOrUrl(raw, autoConnect = true)
        }
    }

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
            setPadding(dp(20), dp(26), dp(20), dp(28))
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
            text = "我的设备无人值守直连 · 扫码秒连 · 硬件解码"
            setTextColor(Color.parseColor("#94A3B8"))
            textSize = 13f
            setPadding(0, dp(4), 0, dp(16))
        }
        root.addView(title)
        root.addView(subtitle)

        // 顶部快捷操作栏：扫码直连 + 粘贴口令秒连
        val quickRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
        }
        val scanBtn = Button(this).apply {
            text = "📷 扫码直连 / 互传"
            isAllCaps = false
            setTextColor(Color.WHITE)
            textSize = 15f
            setTypeface(null, Typeface.BOLD)
            background = roundedBg("#6366F1", null, 14)
            setOnClickListener { startQrScan() }
        }
        val pasteBtn = Button(this).apply {
            text = "📋 粘贴口令秒连"
            isAllCaps = false
            setTextColor(Color.WHITE)
            textSize = 14f
            setTypeface(null, Typeface.BOLD)
            background = roundedBg("#059669", null, 14)
            setOnClickListener { pastePairingFromClipboard() }
        }
        val lpLeft = LinearLayout.LayoutParams(0, dp(52), 1.15f).apply { rightMargin = dp(10) }
        val lpRight = LinearLayout.LayoutParams(0, dp(52), 1f)
        quickRow.addView(scanBtn, lpLeft)
        quickRow.addView(pasteBtn, lpRight)
        root.addView(quickRow, marginParams(bottom = 14))

        // 「我的设备」无人值守直连卡片
        val devicesCard = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundedBg("#181F2C", "#2D384D", 16)
            setPadding(dp(16), dp(14), dp(16), dp(14))
        }
        val devTitle = TextView(this).apply {
            text = "我的设备（点一下直接连，无需对方同意）"
            setTextColor(Color.parseColor("#F8FAFC"))
            textSize = 14.5f
            setTypeface(null, Typeface.BOLD)
        }
        devicesCard.addView(devTitle, marginParams(bottom = 10))
        deviceListContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        devicesCard.addView(deviceListContainer)
        root.addView(devicesCard, marginParams(bottom = 16))

        // 新建/手动连接表单卡片
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = roundedBg("#181F2C", "#2D384D", 16)
            setPadding(dp(18), dp(18), dp(18), dp(18))
        }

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
        card.addView(segBar, marginParams(bottom = 14))

        hostLabel = fieldLabel("电脑 IP / 域名")
        hostEdit = styledInput(prefs.getString("host", "192.168.1.100") ?: "", "例如 192.168.1.100")
        card.addView(hostLabel)
        card.addView(hostEdit, marginParams(top = 6, bottom = 10))

        val portLabel = fieldLabel("端口")
        portEdit = styledInput(prefs.getString("port", "9999") ?: "9999", "默认 9999").apply {
            inputType = InputType.TYPE_CLASS_NUMBER
        }
        card.addView(portLabel)
        card.addView(portEdit, marginParams(top = 6, bottom = 10))

        roomLabel = fieldLabel("中继房间名")
        roomEdit = styledInput(prefs.getString("room", "") ?: "", "与被控端 --room 一致")
        card.addView(roomLabel)
        card.addView(roomEdit, marginParams(top = 6, bottom = 10))

        val secretLabel = fieldLabel("远程安全密码 / 共享密钥")
        secretEdit = styledInput("", "与电脑端固定安全密码一致").apply {
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
        }
        card.addView(secretLabel)
        card.addView(secretEdit, marginParams(top = 6, bottom = 10))

        val aliasLabel = fieldLabel("设备备注（可选）")
        aliasEdit = styledInput("", "例如：家里台式机 / 公司电脑")
        card.addView(aliasLabel)
        card.addView(aliasEdit, marginParams(top = 6, bottom = 10))

        saveDeviceCheck = CheckBox(this).apply {
            text = "保存到「我的设备」（记住远程密码，下次免同意直连）"
            isChecked = true
            setTextColor(Color.parseColor("#CBD5E1"))
            textSize = 13f
        }
        card.addView(saveDeviceCheck, marginParams(bottom = 14))

        val connectBtn = Button(this).apply {
            text = "连接电脑桌面"
            isAllCaps = false
            setTextColor(Color.WHITE)
            textSize = 16f
            setTypeface(null, Typeface.BOLD)
            background = roundedBg("#2563EB", null, 12)
            setOnClickListener { launchFromForm() }
        }
        card.addView(connectBtn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(50)))
        root.addView(card, marginParams(bottom = 16))

        setContentView(scroll)
        setMode(useRelay)
        renderSavedDevices()
    }

    override fun onResume() {
        super.onResume()
        renderSavedDevices()
    }

    private fun loadSavedDevices(): MutableList<SavedDevice> {
        val raw = getSharedPreferences("rc_prefs", MODE_PRIVATE).getString("saved_devices_json", "[]") ?: "[]"
        val list = mutableListOf<SavedDevice>()
        try {
            val arr = JSONArray(raw)
            for (i in 0 until arr.length()) {
                val obj = arr.getJSONObject(i)
                list.add(
                    SavedDevice(
                        alias = obj.optString("alias", ""),
                        useRelay = obj.optBoolean("useRelay", false),
                        host = obj.optString("host", ""),
                        port = obj.optInt("port", 9999),
                        room = obj.optString("room", ""),
                        secret = obj.optString("secret", "")
                    )
                )
            }
        } catch (_: Exception) {
        }
        return list
    }

    private fun saveDevices(list: List<SavedDevice>) {
        val arr = JSONArray()
        for (d in list.take(24)) {
            arr.put(
                JSONObject().apply {
                    put("alias", d.alias)
                    put("useRelay", d.useRelay)
                    put("host", d.host)
                    put("port", d.port)
                    put("room", d.room)
                    put("secret", d.secret)
                }
            )
        }
        getSharedPreferences("rc_prefs", MODE_PRIVATE).edit()
            .putString("saved_devices_json", arr.toString())
            .apply()
    }

    private fun upsertDevice(dev: SavedDevice) {
        val list = loadSavedDevices()
        val key = dev.uniqueKey()
        list.removeAll { it.uniqueKey() == key }
        list.add(0, dev)
        saveDevices(list)
    }

    private fun removeDevice(key: String) {
        val list = loadSavedDevices()
        list.removeAll { it.uniqueKey() == key }
        saveDevices(list)
        renderSavedDevices()
    }

    private fun renderSavedDevices() {
        deviceListContainer.removeAllViews()
        val devices = loadSavedDevices()
        if (devices.isEmpty()) {
            val empty = TextView(this).apply {
                text = "暂无已保存设备。扫码或首次手动连接并勾选「保存到我的设备」后，以后在外面点一下就能直接连回家里电脑。"
                setTextColor(Color.parseColor("#64748B"))
                textSize = 12.5f
                setLineSpacing(dp(3).toFloat(), 1f)
            }
            deviceListContainer.addView(empty)
            return
        }

        for (dev in devices) {
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                background = roundedBg("#101622", "#263147", 12)
                setPadding(dp(12), dp(10), dp(8), dp(10))
            }

            val infoCol = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setOnClickListener { openSession(dev) }
            }
            val nameTxt = TextView(this).apply {
                text = dev.displayTitle()
                setTextColor(Color.parseColor("#F8FAFC"))
                textSize = 14.5f
                setTypeface(null, Typeface.BOLD)
            }
            val addrTxt = TextView(this).apply {
                val tag = if (dev.useRelay) "中继 · ${dev.host}:${dev.port} / ${dev.room}" else "直连 · ${dev.host}:${dev.port}"
                text = "$tag · 无人值守"
                setTextColor(Color.parseColor("#34D399"))
                textSize = 11.5f
            }
            infoCol.addView(nameTxt)
            infoCol.addView(addrTxt)

            val goBtn = Button(this).apply {
                text = "直连"
                isAllCaps = false
                setTextColor(Color.WHITE)
                textSize = 12.5f
                minimumHeight = 0
                minHeight = 0
                minimumWidth = 0
                minWidth = 0
                setPadding(dp(12), dp(6), dp(12), dp(6))
                background = roundedBg("#2563EB", null, 8)
                setOnClickListener { openSession(dev) }
            }

            val delBtn = Button(this).apply {
                text = "×"
                setTextColor(Color.parseColor("#94A3B8"))
                textSize = 16f
                minimumHeight = 0
                minHeight = 0
                minimumWidth = 0
                minWidth = 0
                setPadding(dp(8), dp(4), dp(8), dp(4))
                background = null
                setOnClickListener { removeDevice(dev.uniqueKey()) }
            }

            row.addView(infoCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
            row.addView(goBtn, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                leftMargin = dp(8)
            })
            row.addView(delBtn)
            deviceListContainer.addView(row, marginParams(bottom = 8))
        }
    }

    private fun startQrScan() {
        val options = ScanOptions().apply {
            setDesiredBarcodeFormats(ScanOptions.QR_CODE)
            setPrompt("对准电脑端「共享本机」或「手机互传」二维码")
            setBeepEnabled(false)
            setOrientationLocked(false)
        }
        qrScanner.launch(options)
    }

    private fun pastePairingFromClipboard() {
        val cb = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
        val raw = cb?.primaryClip?.getItemAt(0)?.coerceToText(this)?.toString()?.trim().orEmpty()
        if (raw.isEmpty()) {
            Toast.makeText(this, "剪贴板为空", Toast.LENGTH_SHORT).show()
            return
        }
        handlePairingOrUrl(raw, autoConnect = true)
    }

    private fun handlePairingOrUrl(raw: String, autoConnect: Boolean) {
        if (raw.startsWith("http://", ignoreCase = true) || raw.startsWith("https://", ignoreCase = true)) {
            Toast.makeText(this, "正在打开局域网文件互传页...", Toast.LENGTH_SHORT).show()
            startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(raw)))
            return
        }
        if (raw.startsWith("rc://", ignoreCase = true)) {
            val uri = Uri.parse(raw)
            val host = uri.getQueryParameter("h")?.trim().orEmpty()
            val port = uri.getQueryParameter("p")?.trim().orEmpty()
            val secret = uri.getQueryParameter("s").orEmpty()
            val room = uri.getQueryParameter("room")?.trim().orEmpty()
            val relay = uri.getQueryParameter("r") == "1" || room.isNotEmpty()
            if (host.isEmpty()) {
                Toast.makeText(this, "配对二维码缺少主机地址", Toast.LENGTH_SHORT).show()
                return
            }
            setMode(relay)
            hostEdit.setText(host)
            if (port.isNotEmpty()) portEdit.setText(port)
            if (room.isNotEmpty()) roomEdit.setText(room)
            if (secret.isNotEmpty()) secretEdit.setText(secret)

            if (autoConnect && secret.isNotEmpty()) {
                launchFromForm()
            } else {
                Toast.makeText(this, "已填入连接信息，请补充密码后连接", Toast.LENGTH_SHORT).show()
            }
            return
        }
        Toast.makeText(this, "未识别的二维码或口令：$raw", Toast.LENGTH_SHORT).show()
    }

    private fun setMode(relay: Boolean) {
        useRelay = relay
        directBtn.background = roundedBg(if (!relay) "#2563EB" else "#00000000", null, 9)
        directBtn.setTextColor(Color.parseColor(if (!relay) "#FFFFFF" else "#94A3B8"))
        relayBtn.background = roundedBg(if (relay) "#2563EB" else "#00000000", null, 9)
        relayBtn.setTextColor(Color.parseColor(if (relay) "#FFFFFF" else "#94A3B8"))

        hostLabel.text = if (relay) "中继服务器地址" else "电脑 IP / 域名"
        roomLabel.visibility = if (relay) View.VISIBLE else View.GONE
        roomEdit.visibility = if (relay) View.VISIBLE else View.GONE
    }

    private fun launchFromForm() {
        val host = hostEdit.text.toString().trim()
        val port = portEdit.text.toString().trim().toIntOrNull() ?: 0
        val room = roomEdit.text.toString().trim()
        val secret = secretEdit.text.toString()
        val alias = aliasEdit.text.toString().trim()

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
            Toast.makeText(this, "请填写远程安全密码", Toast.LENGTH_SHORT).show()
            return
        }

        getSharedPreferences("rc_prefs", MODE_PRIVATE).edit()
            .putBoolean("use_relay", useRelay)
            .putString("host", host)
            .putString("port", port.toString())
            .putString("room", room)
            .apply()

        val dev = SavedDevice(alias, useRelay, host, port, room, secret)
        if (saveDeviceCheck.isChecked) {
            upsertDevice(dev)
            renderSavedDevices()
        }
        openSession(dev)
    }

    private fun openSession(dev: SavedDevice) {
        val intent = Intent(this, RemoteSessionActivity::class.java).apply {
            putExtra("use_relay", dev.useRelay)
            putExtra("host", dev.host)
            putExtra("port", dev.port)
            putExtra("room", dev.room)
            putExtra("secret", dev.secret)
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
