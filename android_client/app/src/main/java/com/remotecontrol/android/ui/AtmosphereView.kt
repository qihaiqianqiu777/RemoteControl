package com.remotecontrol.android.ui

import android.content.Context
import android.graphics.BlurMaskFilter
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.RadialGradient
import android.graphics.Shader
import android.view.View

/**
 * Paints the Native atmosphere backdrop once behind the whole screen:
 * warm-white canvas + cool top mist + single soft amber radial glow at upper-right.
 */
class AtmosphereView(
    context: Context,
    mode: Mode = Mode.SCENIC
) : View(context) {

    enum class Mode { SCENIC, QUIET }

    var mode: Mode = mode
        set(value) {
            if (field != value) {
                field = value
                invalidate()
            }
        }

    private val palette: NativePalette = NativeTokens.palette(context)
    private val mistPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val glowPaint = Paint(Paint.ANTI_ALIAS_FLAG)
    private val discPaint = Paint(Paint.ANTI_ALIAS_FLAG)

    private fun dpF(dp: Float): Float = dp * resources.displayMetrics.density

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val w = width.toFloat().coerceAtLeast(1f)
        val h = height.toFloat().coerceAtLeast(1f)

        // 1. Base warm-white (or deep dark) canvas
        canvas.drawColor(palette.canvas)

        if (mode == Mode.SCENIC) {
            // 2. Scenic top vertical mist gradient: #DCE5EB -> #F3EFE8 -> canvas
            val mistH = dpF(520f).coerceAtMost(h)
            mistPaint.shader = LinearGradient(
                0f, 0f, 0f, mistH,
                intArrayOf(palette.mist, palette.mistMid, palette.canvas),
                floatArrayOf(0f, 0.56f, 0.86f),
                Shader.TileMode.CLAMP
            )
            canvas.drawRect(0f, 0f, w, mistH, mistPaint)

            // 3. Soft warm radial glow upper-right, clear of left-aligned hero digits
            val gx = w * 0.82f
            val gy = dpF(165f)
            val radius = (w * 0.52f).coerceAtLeast(dpF(180f))
            val cCenter = if (palette.isDark) Color.argb(72, 243, 203, 132) else Color.argb(140, 242, 201, 122)
            val cMid = if (palette.isDark) Color.argb(24, 243, 203, 132) else Color.argb(42, 242, 201, 122)
            val cEdge = Color.argb(0, 242, 201, 122)
            glowPaint.shader = RadialGradient(
                gx, gy, radius,
                intArrayOf(cCenter, cMid, cEdge),
                floatArrayOf(0f, 0.34f, 1f),
                Shader.TileMode.CLAMP
            )
            canvas.drawCircle(gx, gy, radius, glowPaint)

            // 4. Subtle 28dp cream sun disc inside the glow (light mode)
            if (!palette.isDark) {
                discPaint.color = Color.argb(215, 255, 251, 240)
                discPaint.maskFilter = BlurMaskFilter(dpF(5f), BlurMaskFilter.Blur.NORMAL)
                canvas.drawCircle(gx, gy, dpF(13f), discPaint)
            }
        } else {
            // Quiet backdrop: top 330dp mist fading to transparent + gentler top-right glow
            val mistH = dpF(330f).coerceAtMost(h)
            val mistTop = Color.argb(
                if (palette.isDark) 230 else 230,
                Color.red(palette.mist),
                Color.green(palette.mist),
                Color.blue(palette.mist)
            )
            val mistBottom = Color.argb(
                0,
                Color.red(palette.mist),
                Color.green(palette.mist),
                Color.blue(palette.mist)
            )
            mistPaint.shader = LinearGradient(
                0f, 0f, 0f, mistH,
                intArrayOf(mistTop, mistBottom),
                floatArrayOf(0f, 1f),
                Shader.TileMode.CLAMP
            )
            canvas.drawRect(0f, 0f, w, mistH, mistPaint)

            val gx = w * 0.92f
            val gy = dpF(85f)
            val radius = dpF(250f)
            val cCenter = if (palette.isDark) Color.argb(44, 243, 203, 132) else Color.argb(86, 242, 201, 122)
            val cEdge = Color.argb(0, 242, 201, 122)
            glowPaint.shader = RadialGradient(
                gx, gy, radius,
                intArrayOf(cCenter, cEdge),
                floatArrayOf(0f, 1f),
                Shader.TileMode.CLAMP
            )
            canvas.drawCircle(gx, gy, radius, glowPaint)
        }
    }
}
