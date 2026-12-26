package com.remotecontrol.android

import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Bundle
import android.text.InputType
import android.text.SpannableStringBuilder
import android.text.Spanned
import android.text.TextUtils
import android.text.style.AbsoluteSizeSpan
import android.text.style.ForegroundColorSpan
import android.view.Gravity
import android.view.View
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.appcompat.widget.SwitchCompat
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import com.remotecontrol.android.ui.AtmosphereView
import com.remotecontrol.android.ui.NativeIconKind
import com.remotecontrol.android.ui.NativeLineIconDrawable
import com.remotecontrol.android.ui.NativePalette
import com.remotecontrol.android.ui.NativeTokens
import com.remotecontrol.android.ui.NativeUi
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

    private lateinit var palette: NativePalette
    private lateinit var atmosphereView: AtmosphereView

    private var activeTab = 0 // 0 = 设备 (Hero), 1 = 连接 (Form)
    private var useRelay = false

    // Tab pages
    private lateinit var devicesScroll: ScrollView
    private lateinit var devicesContent: LinearLayout
    private lateinit var connectScroll: ScrollView
    private lateinit var connectContent: LinearLayout

    // Home hero & header views
    private lateinit var brandPillLabel: TextView
    private lateinit var heroFigureText: TextView
    private lateinit var heroStatementText: TextView
    private lateinit var deviceListContainer: LinearLayout

    // Connect form views
    private lateinit var segDirectBtn: TextView
    private lateinit var segRelayBtn: TextView
    private lateinit var hostRowTitle: TextView
    private lateinit var hostEdit: EditText
    private lateinit var portEdit: EditText
    private lateinit var roomRowContainer: LinearLayout
    private lateinit var roomDivider: View
    private lateinit var roomEdit: EditText
    private lateinit var secretEdit: EditText
    private lateinit var aliasEdit: EditText
    private lateinit var saveDeviceSwitch: SwitchCompat

    // Floating tab bar views
    private lateinit var bottomBarContainer: LinearLayout
    private lateinit var tabDevicesBox: LinearLayout
    private lateinit var tabDevicesIcon: ImageView
    private lateinit var tabDevicesLabel: TextView
    private lateinit var tabConnectBox: LinearLayout
    private lateinit var tabConnectIcon: ImageView
    private lateinit var tabConnectLabel: TextView

    private val qrScanner = registerForActivityResult(ScanContract()) { result ->
        val raw = result.contents?.trim()
        if (!raw.isNullOrEmpty()) {
            AppLogger.i("QR", "扫码识别内容: $raw")
            handlePairingOrUrl(raw, autoConnect = true)
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        AppLogger.init(this)
        palette = NativeTokens.palette(this)
        NativeUi.setupEdgeToEdge(this, palette)

        val prefs = getSharedPreferences("rc_prefs", MODE_PRIVATE)
        useRelay = prefs.getBoolean("use_relay", false)

        val root = FrameLayout(this)

        // 1. Atmosphere backdrop behind everything
        atmosphereView = AtmosphereView(this, AtmosphereView.Mode.SCENIC)
        root.addView(
            atmosphereView,
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )

        // 2. Two pages: Tab 0 (Hero Devices) & Tab 1 (Connect Form)
        devicesScroll = buildDevicesPage()
        connectScroll = buildConnectPage()
        root.addView(
            devicesScroll,
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )
        root.addView(
            connectScroll,
            FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT)
        )

        // 3. Floating bottom glass capsule tab bar + detached 62dp glow scan circle
        bottomBarContainer = buildFloatingBottomChrome()
        val bottomLp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.BOTTOM
        ).apply {
            leftMargin = NativeUi.dp(this@MainActivity, NativeTokens.Space.PAGE_HERO)
            rightMargin = NativeUi.dp(this@MainActivity, NativeTokens.Space.PAGE_HERO)
            bottomMargin = NativeUi.dp(this@MainActivity, 20)
        }
        root.addView(bottomBarContainer, bottomLp)

        // Edge-to-edge safe-area insets
        NativeUi.applySystemBarInsets(root) { topInset, bottomInset ->
            val heroPadH = NativeUi.dp(this, NativeTokens.Space.PAGE_HERO)
            val listPadH = NativeUi.dp(this, NativeTokens.Space.PAGE_LIST)
            val bottomClear = bottomInset + NativeUi.dp(this, NativeTokens.Space.BOTTOM_SCROLL_CLEARANCE)
            devicesContent.setPadding(heroPadH, topInset + NativeUi.dp(this, 10), heroPadH, bottomClear)
            connectContent.setPadding(listPadH, topInset + NativeUi.dp(this, 10), listPadH, bottomClear)
            (bottomBarContainer.layoutParams as FrameLayout.LayoutParams).bottomMargin =
                bottomInset + NativeUi.dp(this, 16)
            bottomBarContainer.requestLayout()
        }

        setContentView(root)
        setMode(useRelay)
        switchTab(0)
        renderSavedDevices()

        // Silent background update check
        UpdateChecker.check(this, silent = true) { info ->
            applyUpdateBadge(info.tagName)
        }
    }

    override fun onResume() {
        super.onResume()
        renderSavedDevices()
    }

    // -------------------------------------------------------------------------
    // Tab 0: Hero Screen ("设备") — Scenic Backdrop
    // -------------------------------------------------------------------------
    private fun buildDevicesPage(): ScrollView {
        val scroll = ScrollView(this).apply {
            isFillViewport = true
            isVerticalScrollBarEnabled = false
        }
        devicesContent = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        scroll.addView(devicesContent)

        // Floating top toolbar: left glass pill (brand / update status), right glass circle (check update)
        val topRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val (pill, pillLabel) = NativeUi.createToolbarPill(this, palette, "RemoteControl", NativeIconKind.SPARK) {
            onUpdateActionClicked()
        }
        brandPillLabel = pillLabel
        val updateCircle = NativeUi.createToolbarCircle(
            this,
            palette,
            NativeIconKind.REFRESH,
            "检查更新"
        ) {
            onUpdateActionClicked()
        }
        topRow.addView(pill)
        topRow.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
        topRow.addView(updateCircle)
        devicesContent.addView(topRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MainActivity, 26)
        })

        // Hero block directly on scenic atmosphere (no panel wrapper!)
        val eyebrow = TextView(this).apply {
            text = "无人值守设备"
            setTextColor(palette.ink2)
            textSize = NativeTokens.Type.EYEBROW
            typeface = NativeTokens.Type.semibold
        }
        heroFigureText = TextView(this).apply {
            setTextColor(palette.ink)
            typeface = NativeTokens.Type.medium
            includeFontPadding = false
            setLineSpacing(0f, 1.04f)
        }
        heroStatementText = TextView(this).apply {
            setTextColor(palette.ink)
            textSize = NativeTokens.Type.STATEMENT
            typeface = NativeTokens.Type.semibold
        }
        val curVer = UpdateChecker.currentVersion(this)
        val heroNote = TextView(this).apply {
            text = "当前版本 v$curVer · 硬件解码与端到端加密"
            setTextColor(palette.ink2)
            textSize = NativeTokens.Type.SUBLINE
            typeface = NativeTokens.Type.regular
            fontFeatureSettings = "tnum"
        }

        devicesContent.addView(eyebrow)
        devicesContent.addView(heroFigureText, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            topMargin = NativeUi.dp(this@MainActivity, 2)
        })
        devicesContent.addView(heroStatementText, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            topMargin = NativeUi.dp(this@MainActivity, 6)
        })
        devicesContent.addView(heroNote, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            topMargin = NativeUi.dp(this@MainActivity, 3)
            bottomMargin = NativeUi.dp(this@MainActivity, 28)
        })

        // Quick Actions row (3 equal 24dp glass tiles; at most 1 amber glyph)
        val quickRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
        }
        val tileScan = NativeUi.createQuickActionTile(this, palette, NativeIconKind.QR_SCAN, "扫码直连", amberIcon = true) {
            startQrScan()
        }
        val tilePaste = NativeUi.createQuickActionTile(this, palette, NativeIconKind.CLIPBOARD, "粘贴口令") {
            pastePairingFromClipboard()
        }
        val tileLogs = NativeUi.createQuickActionTile(this, palette, NativeIconKind.LOG, "运行日志") {
            startActivity(Intent(this, LogViewerActivity::class.java))
        }
        val gap = NativeUi.dp(this, NativeTokens.Space.PANEL_GAP_TIGHT)
        quickRow.addView(tileScan, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { rightMargin = gap })
        quickRow.addView(tilePaste, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply { rightMargin = gap })
        quickRow.addView(tileLogs, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        devicesContent.addView(quickRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MainActivity, 20)
        })

        // Saved devices list section
        devicesContent.addView(NativeUi.createSectionLabel(this, palette, "我的设备"))
        val devicesPanel = NativeUi.createGlassPanel(this, palette, NativeTokens.Radius.PANEL)
        devicesPanel.setPadding(0, NativeUi.dp(this, 4), 0, NativeUi.dp(this, 4))
        deviceListContainer = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        devicesPanel.addView(deviceListContainer)
        devicesContent.addView(devicesPanel)

        return scroll
    }

    // -------------------------------------------------------------------------
    // Tab 1: Form Screen ("连接") — Quiet Backdrop
    // -------------------------------------------------------------------------
    private fun buildConnectPage(): ScrollView {
        val prefs = getSharedPreferences("rc_prefs", MODE_PRIVATE)
        val scroll = ScrollView(this).apply {
            isFillViewport = true
            isVerticalScrollBarEnabled = false
        }
        connectContent = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
        }
        scroll.addView(connectContent)

        // Top toolbar circle (right aligned)
        val topRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        topRow.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
        val pasteCircle = NativeUi.createToolbarCircle(this, palette, NativeIconKind.CLIPBOARD, "粘贴口令") {
            pastePairingFromClipboard()
        }
        topRow.addView(pasteCircle)
        connectContent.addView(topRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MainActivity, 8)
        })

        // 34sp bold large title
        val largeTitle = TextView(this).apply {
            text = "连接电脑"
            setTextColor(palette.ink)
            textSize = NativeTokens.Type.LARGE_TITLE
            typeface = NativeTokens.Type.bold
        }
        connectContent.addView(largeTitle, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MainActivity, 14)
        })

        // Native Segmented Control (well track + white raised capsule)
        val segTrack = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            background = GradientDrawable().apply {
                setColor(palette.well)
                cornerRadius = NativeUi.dpF(this@MainActivity, 999f)
            }
            val p = NativeUi.dp(this@MainActivity, 3)
            setPadding(p, p, p, p)
        }
        segDirectBtn = TextView(this).apply {
            text = "局域网直连"
            gravity = Gravity.CENTER
            textSize = NativeTokens.Type.SEGMENT
            isClickable = true
            isFocusable = true
            setOnClickListener { setMode(false) }
        }
        segRelayBtn = TextView(this).apply {
            text = "跨网中继"
            gravity = Gravity.CENTER
            textSize = NativeTokens.Type.SEGMENT
            isClickable = true
            isFocusable = true
            setOnClickListener { setMode(true) }
        }
        val segH = NativeUi.dp(this, NativeTokens.Space.SEGMENT_HEIGHT)
        segTrack.addView(segDirectBtn, LinearLayout.LayoutParams(0, segH, 1f))
        segTrack.addView(segRelayBtn, LinearLayout.LayoutParams(0, segH, 1f))
        connectContent.addView(segTrack, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MainActivity, 16)
        })

        // Native glass list panel for form fields (no boxed inputs — rows with 0.5dp hairlines)
        val formPanel = NativeUi.createGlassPanel(this, palette, NativeTokens.Radius.PANEL)
        formPanel.setPadding(0, NativeUi.dp(this, 4), 0, NativeUi.dp(this, 4))

        val (hostRow, hostTitleView, hostInput) = createFormRow(
            title = "电脑地址",
            initial = prefs.getString("host", "192.168.1.100") ?: "",
            hintText = "例如 192.168.1.100",
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI
        )
        hostRowTitle = hostTitleView
        hostEdit = hostInput
        formPanel.addView(hostRow)
        formPanel.addView(NativeUi.createHairline(this, palette, insetStartDp = NativeTokens.Space.PANEL_PAD_H))

        val (portRow, _, portInput) = createFormRow(
            title = "端口",
            initial = prefs.getString("port", "9999") ?: "9999",
            hintText = "默认 9999",
            inputType = InputType.TYPE_CLASS_NUMBER,
            tabular = true
        )
        portEdit = portInput
        formPanel.addView(portRow)

        roomDivider = NativeUi.createHairline(this, palette, insetStartDp = NativeTokens.Space.PANEL_PAD_H)
        formPanel.addView(roomDivider)

        val (roomRow, _, roomInput) = createFormRow(
            title = "中继房间",
            initial = prefs.getString("room", "") ?: "",
            hintText = "与被控端房间名一致",
            inputType = InputType.TYPE_CLASS_TEXT
        )
        roomRowContainer = roomRow
        roomEdit = roomInput
        formPanel.addView(roomRowContainer)
        formPanel.addView(NativeUi.createHairline(this, palette, insetStartDp = NativeTokens.Space.PANEL_PAD_H))

        val (secretRow, _, secretInput) = createFormRow(
            title = "安全密码",
            initial = "",
            hintText = "电脑端固定密码",
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_PASSWORD
        )
        secretEdit = secretInput
        formPanel.addView(secretRow)
        formPanel.addView(NativeUi.createHairline(this, palette, insetStartDp = NativeTokens.Space.PANEL_PAD_H))

        val (aliasRow, _, aliasInput) = createFormRow(
            title = "设备备注",
            initial = "",
            hintText = "选填，如家里台式机",
            inputType = InputType.TYPE_CLASS_TEXT
        )
        aliasEdit = aliasInput
        formPanel.addView(aliasRow)
        formPanel.addView(NativeUi.createHairline(this, palette, insetStartDp = NativeTokens.Space.PANEL_PAD_H))

        // Save device toggle row
        val toggleRow = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = NativeUi.dp(this@MainActivity, NativeTokens.Space.ROW_TWO_LINE)
            setPadding(
                NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                NativeUi.dp(this@MainActivity, 10),
                NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                NativeUi.dp(this@MainActivity, 10)
            )
        }
        val toggleTextCol = LinearLayout(this).apply { orientation = LinearLayout.VERTICAL }
        val toggleTitle = TextView(this).apply {
            text = "保存到我的设备"
            setTextColor(palette.ink)
            textSize = NativeTokens.Type.ROW_TITLE
            typeface = NativeTokens.Type.regular
        }
        val toggleSub = TextView(this).apply {
            text = "记住安全密码，下次点一下免同意直连"
            setTextColor(palette.ink2)
            textSize = 13.5f
        }
        toggleTextCol.addView(toggleTitle)
        toggleTextCol.addView(toggleSub)

        saveDeviceSwitch = SwitchCompat(this).apply {
            isChecked = true
        }
        toggleRow.addView(toggleTextCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        toggleRow.addView(saveDeviceSwitch)
        formPanel.addView(toggleRow)

        connectContent.addView(formPanel, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            bottomMargin = NativeUi.dp(this@MainActivity, 20)
        })

        // Primary glow capsule button (the ONE glow button on this screen)
        val connectBtn = NativeUi.createPrimaryCapsuleButton(
            this,
            palette,
            "连接电脑桌面",
            NativeIconKind.MONITOR
        ) {
            launchFromForm()
        }
        connectContent.addView(connectBtn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT,
            NativeUi.dp(this, NativeTokens.Space.PRIMARY_BUTTON_HEIGHT)
        ))

        return scroll
    }

    private fun createFormRow(
        title: String,
        initial: String,
        hintText: String,
        inputType: Int,
        tabular: Boolean = false
    ): Triple<LinearLayout, TextView, EditText> {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            minimumHeight = NativeUi.dp(this@MainActivity, NativeTokens.Space.ROW)
            setPadding(
                NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                NativeUi.dp(this@MainActivity, 6),
                NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                NativeUi.dp(this@MainActivity, 6)
            )
        }
        val titleTv = TextView(this).apply {
            text = title
            setTextColor(palette.ink)
            textSize = NativeTokens.Type.ROW_TITLE
            typeface = NativeTokens.Type.regular
        }
        val edit = EditText(this).apply {
            setText(initial)
            hint = hintText
            setTextColor(palette.ink)
            setHintTextColor(palette.ink3)
            textSize = NativeTokens.Type.ROW_TITLE
            typeface = NativeTokens.Type.regular
            gravity = Gravity.END or Gravity.CENTER_VERTICAL
            background = null
            isSingleLine = true
            this.inputType = inputType
            if (tabular) fontFeatureSettings = "tnum"
        }
        row.addView(titleTv, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT,
            LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply {
            rightMargin = NativeUi.dp(this@MainActivity, 14)
        })
        row.addView(edit, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        return Triple(row, titleTv, edit)
    }

    // -------------------------------------------------------------------------
    // Floating Glass Capsule Tab Bar + Detached 62dp Glow QR Circle
    // -------------------------------------------------------------------------
    private fun buildFloatingBottomChrome(): LinearLayout {
        val row = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        val barH = NativeUi.dp(this, NativeTokens.Space.TAB_BAR_HEIGHT)
        val capsule = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = NativeUi.glassDrawable(this@MainActivity, palette, NativeTokens.Radius.FULL)
            NativeUi.applyGlassElevation(this, this@MainActivity, palette, 12f)
            val pad = NativeUi.dp(this@MainActivity, 4)
            setPadding(pad, pad, pad, pad)
        }

        val (box0, icon0, lbl0) = createTabItem("设备", NativeIconKind.MONITOR) { switchTab(0) }
        val (box1, icon1, lbl1) = createTabItem("连接", NativeIconKind.LINK) { switchTab(1) }
        tabDevicesBox = box0; tabDevicesIcon = icon0; tabDevicesLabel = lbl0
        tabConnectBox = box1; tabConnectIcon = icon1; tabConnectLabel = lbl1

        capsule.addView(tabDevicesBox, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))
        capsule.addView(tabConnectBox, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))

        // Detached 62dp QR Scan circle (filled with glow #F2C97A, ink glyph)
        val scanCircle = FrameLayout(this).apply {
            background = GradientDrawable().apply {
                setColor(palette.glow)
                cornerRadius = NativeUi.dpF(this@MainActivity, 999f)
                setStroke(NativeUi.dp(this@MainActivity, 1).coerceAtLeast(1), palette.rimTop)
            }
            NativeUi.applyGlassElevation(this, this@MainActivity, palette, 10f)
            contentDescription = "扫码连接或手机互传"
            isClickable = true
            isFocusable = true
            val iv = ImageView(this@MainActivity).apply {
                setImageDrawable(NativeLineIconDrawable(this@MainActivity, NativeIconKind.QR_SCAN, palette.primaryLabel, sizeDp = 24))
            }
            addView(iv, FrameLayout.LayoutParams(NativeUi.dp(this@MainActivity, 24), NativeUi.dp(this@MainActivity, 24), Gravity.CENTER))
            NativeUi.applyPressFeedback(this)
            setOnClickListener { startQrScan() }
        }

        row.addView(capsule, LinearLayout.LayoutParams(0, barH, 1f).apply {
            rightMargin = NativeUi.dp(this@MainActivity, 12)
        })
        row.addView(scanCircle, LinearLayout.LayoutParams(barH, barH))
        return row
    }

    private fun createTabItem(
        label: String,
        icon: NativeIconKind,
        onClick: () -> Unit
    ): Triple<LinearLayout, ImageView, TextView> {
        val iv = ImageView(this)
        val tv = TextView(this).apply {
            text = label
            textSize = NativeTokens.Type.TAB_LABEL
            typeface = NativeTokens.Type.semibold
            gravity = Gravity.CENTER
        }
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            isClickable = true
            isFocusable = true
            addView(iv, LinearLayout.LayoutParams(NativeUi.dp(this@MainActivity, 22), NativeUi.dp(this@MainActivity, 22)).apply {
                bottomMargin = NativeUi.dp(this@MainActivity, 2)
            })
            addView(tv)
            NativeUi.applyPressFeedback(this)
            setOnClickListener { onClick() }
        }
        return Triple(box, iv, tv)
    }

    private fun switchTab(index: Int) {
        activeTab = index
        devicesScroll.visibility = if (index == 0) View.VISIBLE else View.GONE
        connectScroll.visibility = if (index == 1) View.VISIBLE else View.GONE
        atmosphereView.mode = if (index == 0) AtmosphereView.Mode.SCENIC else AtmosphereView.Mode.QUIET

        val selectedBg = GradientDrawable().apply {
            setColor(palette.well)
            cornerRadius = NativeUi.dpF(this@MainActivity, 999f)
        }

        tabDevicesBox.background = if (index == 0) selectedBg else null
        tabDevicesIcon.setImageDrawable(
            NativeLineIconDrawable(this, NativeIconKind.MONITOR, if (index == 0) palette.tint else palette.ink, sizeDp = 22)
        )
        tabDevicesLabel.setTextColor(if (index == 0) palette.tint else palette.ink)

        tabConnectBox.background = if (index == 1) selectedBg else null
        tabConnectIcon.setImageDrawable(
            NativeLineIconDrawable(this, NativeIconKind.LINK, if (index == 1) palette.tint else palette.ink, sizeDp = 22)
        )
        tabConnectLabel.setTextColor(if (index == 1) palette.tint else palette.ink)
    }

    // -------------------------------------------------------------------------
    // Update checker trigger
    // -------------------------------------------------------------------------
    private fun onUpdateActionClicked() {
        val cached = UpdateChecker.getCachedUpdate()
        if (cached != null) {
            UpdateChecker.showUpdateDialog(this, cached)
        } else {
            UpdateChecker.check(this, silent = false) { info ->
                applyUpdateBadge(info.tagName)
            }
        }
    }

    private fun applyUpdateBadge(latestTag: String) {
        brandPillLabel.text = "新版本 $latestTag"
        brandPillLabel.setTextColor(palette.tint)
    }

    // -------------------------------------------------------------------------
    // Saved Devices Persistence & Native Rendering
    // -------------------------------------------------------------------------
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

    private fun updateHeroFigure(count: Int) {
        val digits = count.toString()
        val unit = " 台"
        val sb = SpannableStringBuilder(digits + unit)
        sb.setSpan(
            AbsoluteSizeSpan(NativeTokens.Type.HERO_FIGURE.toInt(), true),
            0, digits.length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE
        )
        sb.setSpan(
            ForegroundColorSpan(palette.ink),
            0, digits.length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE
        )
        sb.setSpan(
            AbsoluteSizeSpan(NativeTokens.Type.HERO_UNIT.toInt(), true),
            digits.length, sb.length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE
        )
        sb.setSpan(
            ForegroundColorSpan(palette.ink2),
            digits.length, sb.length, Spanned.SPAN_EXCLUSIVE_EXCLUSIVE
        )
        heroFigureText.text = sb
        heroStatementText.text = if (count > 0) {
            "点一下下方设备即可免同意直连"
        } else {
            "扫码配对电脑，或点击下方手动连接"
        }
    }

    private fun renderSavedDevices() {
        deviceListContainer.removeAllViews()
        val devices = loadSavedDevices()
        updateHeroFigure(devices.size)

        if (devices.isEmpty()) {
            val empty = TextView(this).apply {
                text = "暂无已保存设备。扫描电脑「共享本机」二维码，或首次手动连接并开启「保存到我的设备」后，以后点一下就能直接连回家里电脑。"
                setTextColor(palette.ink2)
                textSize = NativeTokens.Type.SUBLINE
                setLineSpacing(NativeUi.dp(this@MainActivity, 4).toFloat(), 1f)
                setPadding(
                    NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                    NativeUi.dp(this@MainActivity, 18),
                    NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                    NativeUi.dp(this@MainActivity, 18)
                )
            }
            deviceListContainer.addView(empty)
            return
        }

        devices.forEachIndexed { idx, dev ->
            val isCurrent = (idx == 0) // At most ONE amber current row per list (DESIGN.md)
            val row = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                minimumHeight = NativeUi.dp(this@MainActivity, NativeTokens.Space.ROW_TWO_LINE)
                setPadding(
                    NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                    NativeUi.dp(this@MainActivity, 10),
                    NativeUi.dp(this@MainActivity, NativeTokens.Space.PANEL_PAD_H),
                    NativeUi.dp(this@MainActivity, 10)
                )
                isClickable = true
                isFocusable = true
                NativeUi.applyPressFeedback(this)
                setOnClickListener { openSession(dev) }
                setOnLongClickListener {
                    confirmRemoveDevice(dev)
                    true
                }
            }

            // Bare 18dp line icon in 30dp column (no colored icon box!)
            val iconKind = if (dev.useRelay) NativeIconKind.RELAY else NativeIconKind.MONITOR
            val iconBox = FrameLayout(this).apply {
                layoutParams = LinearLayout.LayoutParams(NativeUi.dp(this@MainActivity, 30), NativeUi.dp(this@MainActivity, 30)).apply {
                    rightMargin = NativeUi.dp(this@MainActivity, 12)
                }
                val iv = ImageView(this@MainActivity).apply {
                    setImageDrawable(
                        NativeLineIconDrawable(
                            this@MainActivity,
                            iconKind,
                            if (isCurrent) palette.tint else palette.ink2,
                            sizeDp = 18
                        )
                    )
                }
                addView(iv, FrameLayout.LayoutParams(NativeUi.dp(this@MainActivity, 18), NativeUi.dp(this@MainActivity, 18), Gravity.CENTER))
            }

            val infoCol = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
            }
            val nameTxt = TextView(this).apply {
                text = dev.displayTitle()
                setTextColor(palette.ink)
                textSize = NativeTokens.Type.ROW_TITLE
                typeface = if (isCurrent) NativeTokens.Type.semibold else NativeTokens.Type.regular
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            }
            val addrTxt = TextView(this).apply {
                text = if (dev.useRelay) "中继 · ${dev.host}:${dev.port} / ${dev.room}" else "直连 · ${dev.host}:${dev.port}"
                setTextColor(if (isCurrent) palette.tint else palette.ink2)
                textSize = 14f
                fontFeatureSettings = "tnum"
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            }
            infoCol.addView(nameTxt)
            infoCol.addView(addrTxt)

            val trailVal = TextView(this).apply {
                text = "直连"
                setTextColor(if (isCurrent) palette.ink else palette.ink2)
                textSize = NativeTokens.Type.SUBLINE
                typeface = if (isCurrent) NativeTokens.Type.semibold else NativeTokens.Type.regular
            }

            val chevron = ImageView(this).apply {
                setImageDrawable(NativeLineIconDrawable(this@MainActivity, NativeIconKind.CHEVRON, palette.ink3, sizeDp = 14))
            }

            val delBtn = FrameLayout(this).apply {
                contentDescription = "删除设备"
                isClickable = true
                isFocusable = true
                val iv = ImageView(this@MainActivity).apply {
                    setImageDrawable(NativeLineIconDrawable(this@MainActivity, NativeIconKind.CLOSE, palette.ink3, sizeDp = 14))
                }
                addView(iv, FrameLayout.LayoutParams(NativeUi.dp(this@MainActivity, 14), NativeUi.dp(this@MainActivity, 14), Gravity.CENTER))
                setOnClickListener { confirmRemoveDevice(dev) }
            }

            row.addView(iconBox)
            row.addView(infoCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
            row.addView(trailVal, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                leftMargin = NativeUi.dp(this@MainActivity, 8)
                rightMargin = NativeUi.dp(this@MainActivity, 4)
            })
            row.addView(chevron, LinearLayout.LayoutParams(NativeUi.dp(this, 14), NativeUi.dp(this, 14)).apply {
                rightMargin = NativeUi.dp(this@MainActivity, 4)
            })
            row.addView(delBtn, LinearLayout.LayoutParams(NativeUi.dp(this, 32), NativeUi.dp(this, 32)))

            deviceListContainer.addView(row)
            if (idx < devices.lastIndex) {
                deviceListContainer.addView(NativeUi.createHairline(this, palette))
            }
        }
    }

    private fun renameDevice(key: String, newAlias: String) {
        val list = loadSavedDevices()
        val idx = list.indexOfFirst { it.uniqueKey() == key }
        if (idx >= 0) {
            list[idx] = list[idx].copy(alias = newAlias.trim())
            saveDevices(list)
            renderSavedDevices()
        }
    }

    private fun buildDevicePairingUri(dev: SavedDevice): String {
        val builder = Uri.Builder()
            .scheme("rc")
            .authority("connect")
            .appendQueryParameter("h", dev.host)
            .appendQueryParameter("p", dev.port.toString())
        if (dev.useRelay) {
            builder.appendQueryParameter("r", "1")
            if (dev.room.isNotBlank()) builder.appendQueryParameter("room", dev.room)
        }
        if (dev.secret.isNotBlank()) {
            builder.appendQueryParameter("s", dev.secret)
        }
        return builder.build().toString()
    }

    private fun confirmRemoveDevice(dev: SavedDevice) {
        val input = EditText(this).apply {
            setText(dev.alias)
            hint = "例如：家里台式机 / 公司电脑"
            isSingleLine = true
            setPadding(NativeUi.dp(this@MainActivity, 18), NativeUi.dp(this@MainActivity, 12), NativeUi.dp(this@MainActivity, 18), NativeUi.dp(this@MainActivity, 12))
        }
        AlertDialog.Builder(this)
            .setTitle("管理设备：${dev.displayTitle()}")
            .setMessage("可修改备注名称、复制连接口令发给其他设备，或移除该设备：")
            .setView(input)
            .setPositiveButton("保存名称") { _, _ ->
                renameDevice(dev.uniqueKey(), input.text.toString())
            }
            .setNeutralButton("复制口令") { _, _ ->
                val uri = buildDevicePairingUri(dev)
                val cb = getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                cb?.setPrimaryClip(android.content.ClipData.newPlainText("RemoteControl", uri))
                Toast.makeText(this, "已复制连接口令，可发给电脑或手机粘贴直连", Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton("移除设备") { _, _ ->
                removeDevice(dev.uniqueKey())
            }
            .show()
    }

    // -------------------------------------------------------------------------
    // QR Scan & Pairing / Native MobileDrop Routing
    // -------------------------------------------------------------------------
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
        // 1. Desktop "手机互传" QR code (http://<ip>:<port>/?t=<token>) -> open NATIVE MobileDropActivity!
        if (raw.startsWith("http://", ignoreCase = true) || raw.startsWith("https://", ignoreCase = true)) {
            val uri = Uri.parse(raw)
            val token = uri.getQueryParameter("t").orEmpty()
            if (token.isNotEmpty()) {
                val intent = Intent(this, MobileDropActivity::class.java).apply {
                    putExtra("drop_url", raw)
                }
                startActivity(intent)
                return
            }
            // Non-RemoteControl web URL fallback
            startActivity(Intent(Intent.ACTION_VIEW, uri))
            return
        }

        // 2. Desktop "共享本机" remote control QR code (rc://connect?...) -> connect natively inside App!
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
                switchTab(1)
                Toast.makeText(this, "已填入连接信息，请补充安全密码后连接", Toast.LENGTH_SHORT).show()
            }
            return
        }

        Toast.makeText(this, "未识别的二维码或口令：$raw", Toast.LENGTH_SHORT).show()
    }

    private fun setMode(relay: Boolean) {
        useRelay = relay
        val activeBg = GradientDrawable().apply {
            setColor(palette.segmentSelected)
            cornerRadius = NativeUi.dpF(this@MainActivity, 999f)
        }

        segDirectBtn.background = if (!relay) activeBg else null
        segDirectBtn.setTextColor(palette.ink)
        segDirectBtn.typeface = if (!relay) NativeTokens.Type.semibold else NativeTokens.Type.medium
        segDirectBtn.elevation = if (!relay && !palette.isDark) NativeUi.dpF(this, 2f) else 0f

        segRelayBtn.background = if (relay) activeBg else null
        segRelayBtn.setTextColor(palette.ink)
        segRelayBtn.typeface = if (relay) NativeTokens.Type.semibold else NativeTokens.Type.medium
        segRelayBtn.elevation = if (relay && !palette.isDark) NativeUi.dpF(this, 2f) else 0f

        hostRowTitle.text = if (relay) "中继地址" else "电脑地址"
        roomRowContainer.visibility = if (relay) View.VISIBLE else View.GONE
        roomDivider.visibility = if (relay) View.VISIBLE else View.GONE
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
        if (saveDeviceSwitch.isChecked) {
            upsertDevice(dev)
            renderSavedDevices()
        }
        openSession(dev)
    }

    private fun openSession(dev: SavedDevice) {
        AppLogger.i("Connect", "启动远程会话: ${dev.displayTitle()} (${if (dev.useRelay) "中继 room=${dev.room}" else "直连"} ${dev.host}:${dev.port})")
        val intent = Intent(this, RemoteSessionActivity::class.java).apply {
            putExtra("use_relay", dev.useRelay)
            putExtra("host", dev.host)
            putExtra("port", dev.port)
            putExtra("room", dev.room)
            putExtra("secret", dev.secret)
        }
        startActivity(intent)
    }
}
