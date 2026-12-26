package com.remotecontrol.android.ui

import android.content.Context
import android.graphics.Canvas
import android.graphics.ColorFilter
import android.graphics.Paint
import android.graphics.Path
import android.graphics.PixelFormat
import android.graphics.RectF
import android.graphics.drawable.Drawable

/**
 * Clean 2dp-stroke line icon set for the Native design system (no emoji icons).
 */
enum class NativeIconKind {
    MONITOR,
    LINK,
    QR_SCAN,
    CLIPBOARD,
    REFRESH,
    BACK,
    CHEVRON,
    UPLOAD,
    DOWNLOAD,
    FILE,
    CLOSE,
    SPARK,
    BROWSER,
    RELAY,
    TOUCHPAD,
    KEYBOARD,
    LOG
}

class NativeLineIconDrawable(
    private val context: Context,
    private val kind: NativeIconKind,
    private val tintColor: Int,
    private val sizeDp: Int = 20,
    private val strokeDp: Float = 1.9f
) : Drawable() {

    private val density: Float = context.resources.displayMetrics.density

    private val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        strokeCap = Paint.Cap.ROUND
        strokeJoin = Paint.Join.ROUND
        color = tintColor
        strokeWidth = strokeDp * density
    }

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.FILL
        color = tintColor
    }

    override fun getIntrinsicWidth(): Int = (sizeDp * density).toInt()
    override fun getIntrinsicHeight(): Int = (sizeDp * density).toInt()

    override fun draw(canvas: Canvas) {
        val b = bounds
        val size = minOf(b.width(), b.height()).toFloat().coerceAtLeast(1f)
        val ox = b.left + (b.width() - size) / 2f
        val oy = b.top + (b.height() - size) / 2f

        fun x(v: Float) = ox + v * size / 24f
        fun y(v: Float) = oy + v * size / 24f
        val r = size / 24f

        when (kind) {
            NativeIconKind.MONITOR -> {
                canvas.drawRoundRect(RectF(x(3f), y(4f), x(21f), y(16.5f)), 2.5f * r, 2.5f * r, paint)
                canvas.drawLine(x(9f), y(20f), x(15f), y(20f), paint)
                canvas.drawLine(x(12f), y(16.5f), x(12f), y(20f), paint)
            }
            NativeIconKind.LINK -> {
                val p1 = Path().apply {
                    moveTo(x(10f), y(14f))
                    lineTo(x(14f), y(10f))
                }
                canvas.drawPath(p1, paint)
                canvas.drawRoundRect(RectF(x(3.5f), y(11.5f), x(12.5f), y(20.5f)), 4.5f * r, 4.5f * r, paint)
                canvas.drawRoundRect(RectF(x(11.5f), y(3.5f), x(20.5f), y(12.5f)), 4.5f * r, 4.5f * r, paint)
            }
            NativeIconKind.QR_SCAN -> {
                // Four viewfinder corners + center scan line
                val corners = Path().apply {
                    moveTo(x(4f), y(8.5f)); lineTo(x(4f), y(5.5f)); quadTo(x(4f), y(4f), x(5.5f), y(4f)); lineTo(x(8.5f), y(4f))
                    moveTo(x(15.5f), y(4f)); lineTo(x(18.5f), y(4f)); quadTo(x(20f), y(4f), x(20f), y(5.5f)); lineTo(x(20f), y(8.5f))
                    moveTo(x(20f), y(15.5f)); lineTo(x(20f), y(18.5f)); quadTo(x(20f), y(20f), x(18.5f), y(20f)); lineTo(x(15.5f), y(20f))
                    moveTo(x(8.5f), y(20f)); lineTo(x(5.5f), y(20f)); quadTo(x(4f), y(20f), x(4f), y(18.5f)); lineTo(x(4f), y(15.5f))
                }
                canvas.drawPath(corners, paint)
                canvas.drawLine(x(6.5f), y(12f), x(17.5f), y(12f), paint)
            }
            NativeIconKind.CLIPBOARD -> {
                canvas.drawRoundRect(RectF(x(5.5f), y(5f), x(18.5f), y(20.5f)), 2.5f * r, 2.5f * r, paint)
                canvas.drawRoundRect(RectF(x(9f), y(3f), x(15f), y(6.5f)), 1.5f * r, 1.5f * r, paint)
                canvas.drawLine(x(9f), y(11.5f), x(15f), y(11.5f), paint)
                canvas.drawLine(x(9f), y(15.5f), x(13.5f), y(15.5f), paint)
            }
            NativeIconKind.REFRESH -> {
                canvas.drawArc(RectF(x(4.5f), y(4.5f), x(19.5f), y(19.5f)), -55f, 285f, false, paint)
                val arrow = Path().apply {
                    moveTo(x(15.5f), y(4.2f))
                    lineTo(x(19.2f), y(6.8f))
                    lineTo(x(15.2f), y(8.8f))
                }
                canvas.drawPath(arrow, paint)
            }
            NativeIconKind.BACK -> {
                val p = Path().apply {
                    moveTo(x(15f), y(5.5f))
                    lineTo(x(8.5f), y(12f))
                    lineTo(x(15f), y(18.5f))
                }
                canvas.drawPath(p, paint)
            }
            NativeIconKind.CHEVRON -> {
                val p = Path().apply {
                    moveTo(x(9.5f), y(6f))
                    lineTo(x(15.5f), y(12f))
                    lineTo(x(9.5f), y(18f))
                }
                canvas.drawPath(p, paint)
            }
            NativeIconKind.UPLOAD -> {
                canvas.drawLine(x(12f), y(15.5f), x(12f), y(5f), paint)
                val head = Path().apply {
                    moveTo(x(7.5f), y(9.5f)); lineTo(x(12f), y(5f)); lineTo(x(16.5f), y(9.5f))
                }
                canvas.drawPath(head, paint)
                val tray = Path().apply {
                    moveTo(x(5f), y(15.5f)); lineTo(x(5f), y(18.5f)); quadTo(x(5f), y(19.8f), x(6.5f), y(19.8f))
                    lineTo(x(17.5f), y(19.8f)); quadTo(x(19f), y(19.8f), x(19f), y(18.5f)); lineTo(x(19f), y(15.5f))
                }
                canvas.drawPath(tray, paint)
            }
            NativeIconKind.DOWNLOAD -> {
                canvas.drawLine(x(12f), y(4.5f), x(12f), y(15f), paint)
                val head = Path().apply {
                    moveTo(x(7.5f), y(10.8f)); lineTo(x(12f), y(15.3f)); lineTo(x(16.5f), y(10.8f))
                }
                canvas.drawPath(head, paint)
                val tray = Path().apply {
                    moveTo(x(5f), y(16f)); lineTo(x(5f), y(18.5f)); quadTo(x(5f), y(19.8f), x(6.5f), y(19.8f))
                    lineTo(x(17.5f), y(19.8f)); quadTo(x(19f), y(19.8f), x(19f), y(18.5f)); lineTo(x(19f), y(16f))
                }
                canvas.drawPath(tray, paint)
            }
            NativeIconKind.FILE -> {
                val p = Path().apply {
                    moveTo(x(6.5f), y(3.8f)); lineTo(x(14f), y(3.8f)); lineTo(x(18f), y(7.8f))
                    lineTo(x(18f), y(20.2f)); lineTo(x(6.5f), y(20.2f)); close()
                }
                canvas.drawPath(p, paint)
                canvas.drawLine(x(14f), y(3.8f), x(14f), y(7.8f), paint)
                canvas.drawLine(x(14f), y(7.8f), x(18f), y(7.8f), paint)
            }
            NativeIconKind.CLOSE -> {
                canvas.drawLine(x(7f), y(7f), x(17f), y(17f), paint)
                canvas.drawLine(x(17f), y(7f), x(7f), y(17f), paint)
            }
            NativeIconKind.SPARK -> {
                // Navigation arrow / active beacon mark (like reference pill glyph)
                val p = Path().apply {
                    moveTo(x(4.5f), y(11.5f))
                    lineTo(x(19.5f), y(4.8f))
                    lineTo(x(12.8f), y(19.5f))
                    lineTo(x(11.2f), y(13f))
                    close()
                }
                canvas.drawPath(p, fillPaint)
            }
            NativeIconKind.BROWSER -> {
                canvas.drawCircle(x(12f), y(12f), 8f * r, paint)
                canvas.drawLine(x(4.5f), y(12f), x(19.5f), y(12f), paint)
                canvas.drawOval(RectF(x(8.5f), y(4.2f), x(15.5f), y(19.8f)), paint)
            }
            NativeIconKind.RELAY -> {
                canvas.drawCircle(x(12f), y(12f), 2.2f * r, fillPaint)
                canvas.drawArc(RectF(x(7f), y(7f), x(17f), y(17f)), -45f, 90f, false, paint)
                canvas.drawArc(RectF(x(7f), y(7f), x(17f), y(17f)), 135f, 90f, false, paint)
                canvas.drawArc(RectF(x(3.5f), y(3.5f), x(20.5f), y(20.5f)), -45f, 90f, false, paint)
                canvas.drawArc(RectF(x(3.5f), y(3.5f), x(20.5f), y(20.5f)), 135f, 90f, false, paint)
            }
            NativeIconKind.TOUCHPAD -> {
                canvas.drawRoundRect(RectF(x(3.5f), y(5f), x(20.5f), y(19f)), 3f * r, 3f * r, paint)
                canvas.drawLine(x(3.5f), y(14.5f), x(20.5f), y(14.5f), paint)
                canvas.drawLine(x(12f), y(14.5f), x(12f), y(19f), paint)
            }
            NativeIconKind.KEYBOARD -> {
                canvas.drawRoundRect(RectF(x(3f), y(6f), x(21f), y(18f)), 2.5f * r, 2.5f * r, paint)
                canvas.drawLine(x(7f), y(10f), x(8.5f), y(10f), paint)
                canvas.drawLine(x(11.2f), y(10f), x(12.8f), y(10f), paint)
                canvas.drawLine(x(15.5f), y(10f), x(17f), y(10f), paint)
                canvas.drawLine(x(8f), y(14.5f), x(16f), y(14.5f), paint)
            }
            NativeIconKind.LOG -> {
                canvas.drawRoundRect(RectF(x(4.5f), y(3.8f), x(19.5f), y(20.2f)), 2.5f * r, 2.5f * r, paint)
                canvas.drawLine(x(8f), y(9f), x(16f), y(9f), paint)
                canvas.drawLine(x(8f), y(12.5f), x(16f), y(12.5f), paint)
                canvas.drawLine(x(8f), y(16f), x(13f), y(16f), paint)
            }
        }
    }

    override fun setAlpha(alpha: Int) {
        paint.alpha = alpha
        fillPaint.alpha = alpha
    }

    override fun setColorFilter(colorFilter: ColorFilter?) {
        paint.colorFilter = colorFilter
        fillPaint.colorFilter = colorFilter
    }

    @Deprecated("Deprecated in Java")
    override fun getOpacity(): Int = PixelFormat.TRANSLUCENT
}
