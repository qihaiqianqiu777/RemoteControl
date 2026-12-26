package com.remotecontrol.android.ui

import android.app.Activity
import android.content.Context
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.widget.FrameLayout
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.TextView
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat

/**
 * Reusable Native UI primitives built strictly from NativeTokens.
 */
object NativeUi {

    fun dp(context: Context, value: Int): Int =
        (value * context.resources.displayMetrics.density).toInt()

    fun dpF(context: Context, value: Float): Float =
        value * context.resources.displayMetrics.density

    fun setupEdgeToEdge(activity: Activity, palette: NativePalette) {
        WindowCompat.setDecorFitsSystemWindows(activity.window, false)
        activity.window.statusBarColor = Color.TRANSPARENT
        activity.window.navigationBarColor = Color.TRANSPARENT
        val controller = WindowCompat.getInsetsController(activity.window, activity.window.decorView)
        controller.isAppearanceLightStatusBars = !palette.isDark
        controller.isAppearanceLightNavigationBars = !palette.isDark
    }

    fun applySystemBarInsets(view: View, onInsets: (top: Int, bottom: Int) -> Unit) {
        ViewCompat.setOnApplyWindowInsetsListener(view) { _, insets ->
            val bars = insets.getInsets(
                WindowInsetsCompat.Type.statusBars() or WindowInsetsCompat.Type.navigationBars()
            )
            onInsets(bars.top, bars.bottom)
            insets
        }
    }

    fun glassDrawable(
        context: Context,
        palette: NativePalette,
        radiusDp: Int,
        clear: Boolean = false
    ): GradientDrawable {
        return GradientDrawable().apply {
            setColor(if (clear) palette.glassClear else palette.glass)
            cornerRadius = if (radiusDp >= NativeTokens.Radius.FULL) {
                dpF(context, 999f)
            } else {
                dpF(context, radiusDp.toFloat())
            }
            setStroke(dp(context, 1).coerceAtLeast(1), palette.rimTop)
        }
    }

    fun applyGlassElevation(view: View, context: Context, palette: NativePalette, elevationDp: Float = 10f) {
        if (palette.isDark) {
            view.elevation = 0f
            return
        }
        view.elevation = dpF(context, elevationDp)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            view.outlineAmbientShadowColor = palette.shadowColor
            view.outlineSpotShadowColor = palette.shadowColor
        }
    }

    fun applyPressFeedback(view: View) {
        view.setOnTouchListener { v, event ->
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    v.animate().scaleX(0.97f).scaleY(0.97f).alpha(0.72f).setDuration(110).start()
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    v.animate().scaleX(1f).scaleY(1f).alpha(1f).setDuration(140).start()
                }
            }
            false
        }
    }

    fun createGlassPanel(
        context: Context,
        palette: NativePalette,
        radiusDp: Int = NativeTokens.Radius.PANEL,
        clear: Boolean = false
    ): LinearLayout {
        return LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            background = glassDrawable(context, palette, radiusDp, clear)
            applyGlassElevation(this, context, palette, 10f)
        }
    }

    fun createToolbarCircle(
        context: Context,
        palette: NativePalette,
        icon: NativeIconKind,
        contentDescriptionText: String,
        iconColor: Int = palette.ink,
        onClick: () -> Unit
    ): FrameLayout {
        val size = dp(context, NativeTokens.Space.TOOLBAR_CIRCLE)
        return FrameLayout(context).apply {
            layoutParams = LinearLayout.LayoutParams(size, size)
            background = glassDrawable(context, palette, NativeTokens.Radius.FULL)
            applyGlassElevation(this, context, palette, 8f)
            contentDescription = contentDescriptionText
            isClickable = true
            isFocusable = true
            val iv = ImageView(context).apply {
                setImageDrawable(NativeLineIconDrawable(context, icon, iconColor, sizeDp = 20))
            }
            addView(
                iv,
                FrameLayout.LayoutParams(dp(context, 20), dp(context, 20), Gravity.CENTER)
            )
            applyPressFeedback(this)
            setOnClickListener { onClick() }
        }
    }

    fun createToolbarPill(
        context: Context,
        palette: NativePalette,
        labelText: String,
        icon: NativeIconKind = NativeIconKind.SPARK,
        onClick: () -> Unit
    ): Pair<LinearLayout, TextView> {
        val h = dp(context, NativeTokens.Space.TOOLBAR_CIRCLE)
        val labelView = TextView(context).apply {
            text = labelText
            setTextColor(palette.ink)
            textSize = 15.5f
            typeface = NativeTokens.Type.semibold
            isSingleLine = true
        }
        val pill = LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            layoutParams = LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, h)
            background = glassDrawable(context, palette, NativeTokens.Radius.FULL)
            applyGlassElevation(this, context, palette, 8f)
            setPadding(dp(context, 14), 0, dp(context, 16), 0)
            isClickable = true
            isFocusable = true

            val iv = ImageView(context).apply {
                setImageDrawable(NativeLineIconDrawable(context, icon, palette.tint, sizeDp = 15))
            }
            addView(
                iv,
                LinearLayout.LayoutParams(dp(context, 15), dp(context, 15)).apply {
                    rightMargin = dp(context, 8)
                }
            )
            addView(labelView)
            applyPressFeedback(this)
            setOnClickListener { onClick() }
        }
        return pill to labelView
    }

    /**
     * Single primary glow capsule button (50dp tall, #F2C97A fill, #111113 ink label).
     */
    fun createPrimaryCapsuleButton(
        context: Context,
        palette: NativePalette,
        labelText: String,
        icon: NativeIconKind? = null,
        onClick: () -> Unit
    ): LinearLayout {
        return LinearLayout(context).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER
            background = GradientDrawable().apply {
                setColor(palette.glow)
                cornerRadius = dpF(context, 999f)
                setStroke(dp(context, 1).coerceAtLeast(1), palette.rimTop)
            }
            applyGlassElevation(this, context, palette, 6f)
            minimumHeight = dp(context, NativeTokens.Space.PRIMARY_BUTTON_HEIGHT)
            setPadding(dp(context, 20), 0, dp(context, 20), 0)
            isClickable = true
            isFocusable = true

            if (icon != null) {
                val iv = ImageView(context).apply {
                    setImageDrawable(NativeLineIconDrawable(context, icon, palette.primaryLabel, sizeDp = 18))
                }
                addView(
                    iv,
                    LinearLayout.LayoutParams(dp(context, 18), dp(context, 18)).apply {
                        rightMargin = dp(context, 8)
                    }
                )
            }
            val tv = TextView(context).apply {
                text = labelText
                setTextColor(palette.primaryLabel)
                textSize = NativeTokens.Type.ROW_TITLE
                typeface = NativeTokens.Type.semibold
            }
            addView(tv)
            applyPressFeedback(this)
            setOnClickListener { onClick() }
        }
    }

    fun createQuickActionTile(
        context: Context,
        palette: NativePalette,
        icon: NativeIconKind,
        labelText: String,
        amberIcon: Boolean = false,
        onClick: () -> Unit
    ): LinearLayout {
        return LinearLayout(context).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            background = glassDrawable(context, palette, NativeTokens.Radius.TILE)
            applyGlassElevation(this, context, palette, 8f)
            minimumHeight = dp(context, 76)
            setPadding(dp(context, 10), dp(context, 12), dp(context, 10), dp(context, 12))
            isClickable = true
            isFocusable = true

            val iv = ImageView(context).apply {
                setImageDrawable(
                    NativeLineIconDrawable(
                        context,
                        icon,
                        if (amberIcon) palette.tint else palette.ink2,
                        sizeDp = 22
                    )
                )
            }
            val tv = TextView(context).apply {
                text = labelText
                setTextColor(palette.ink)
                textSize = 13f
                typeface = NativeTokens.Type.medium
                gravity = Gravity.CENTER
            }
            addView(iv, LinearLayout.LayoutParams(dp(context, 22), dp(context, 22)).apply {
                bottomMargin = dp(context, 6)
            })
            addView(tv)
            applyPressFeedback(this)
            setOnClickListener { onClick() }
        }
    }

    fun createHairline(context: Context, palette: NativePalette, insetStartDp: Int = NativeTokens.Space.ROW_DIVIDER_INSET): View {
        return View(context).apply {
            setBackgroundColor(palette.hairline)
            layoutParams = LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                dp(context, 1).coerceAtLeast(1)
            ).apply {
                leftMargin = dp(context, insetStartDp)
            }
            alpha = 0.7f
        }
    }

    fun createSectionLabel(context: Context, palette: NativePalette, text: String): TextView {
        return TextView(context).apply {
            this.text = text
            setTextColor(palette.ink2)
            textSize = NativeTokens.Type.LABEL
            typeface = NativeTokens.Type.semibold
            setPadding(dp(context, 14), 0, dp(context, 14), dp(context, 8))
        }
    }
}
