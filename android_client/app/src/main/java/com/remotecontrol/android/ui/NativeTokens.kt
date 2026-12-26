package com.remotecontrol.android.ui

import android.content.Context
import android.content.res.Configuration
import android.graphics.Color
import android.graphics.Typeface

/**
 * Unified Design System Tokens for the "Native" visual language (see root DESIGN.md).
 * Single source of truth for palette, radius scale, spacing, and typography roles.
 */
data class NativePalette(
    val isDark: Boolean,
    val canvas: Int,
    val well: Int,
    val hairline: Int,
    val ink: Int,
    val ink2: Int,
    val ink3: Int,
    val tint: Int,
    val glow: Int,
    val mist: Int,
    val mistMid: Int,
    val glass: Int,
    val glassClear: Int,
    val rimTop: Int,
    val rimBottom: Int,
    val segmentSelected: Int,
    val primaryLabel: Int,
    val error: Int,
    val success: Int,
    val shadowColor: Int
)

object NativeTokens {
    val Light = NativePalette(
        isDark = false,
        canvas = Color.parseColor("#F6F6F4"),
        well = Color.parseColor("#ECECE9"),
        hairline = Color.parseColor("#DCDCD8"),
        ink = Color.parseColor("#111113"),
        ink2 = Color.parseColor("#6E6E73"),
        ink3 = Color.parseColor("#B4B4B9"),
        tint = Color.parseColor("#B4791F"),
        glow = Color.parseColor("#F2C97A"),
        mist = Color.parseColor("#DCE5EB"),
        mistMid = Color.parseColor("#F3EFE8"),
        glass = Color.argb(204, 255, 255, 255),       // ~0.80 white for crisp glass without backdrop blur
        glassClear = Color.argb(148, 255, 255, 255),  // ~0.58 white over scenic mist
        rimTop = Color.argb(242, 255, 255, 255),      // 95% white
        rimBottom = Color.argb(80, 255, 255, 255),    // ~31% white
        segmentSelected = Color.WHITE,
        primaryLabel = Color.parseColor("#111113"),   // Always ink on glow
        error = Color.parseColor("#C2452D"),
        success = Color.parseColor("#3F7D58"),
        shadowColor = Color.argb(28, 17, 17, 19)
    )

    val Dark = NativePalette(
        isDark = true,
        canvas = Color.parseColor("#0B0B0D"),
        well = Color.parseColor("#2A2A2E"),
        hairline = Color.parseColor("#303034"),
        ink = Color.parseColor("#F5F5F7"),
        ink2 = Color.parseColor("#98989F"),
        ink3 = Color.parseColor("#4A4A50"),
        tint = Color.parseColor("#E9B45C"),
        glow = Color.parseColor("#F3CB84"),
        mist = Color.parseColor("#141A20"),
        mistMid = Color.parseColor("#101216"),
        glass = Color.argb(178, 44, 44, 48),          // ~0.70 dark glass
        glassClear = Color.argb(122, 44, 44, 48),     // ~0.48 dark clear glass
        rimTop = Color.argb(46, 255, 255, 255),       // 18% white
        rimBottom = Color.argb(10, 255, 255, 255),    // 4% white
        segmentSelected = Color.parseColor("#3A3A3F"),
        primaryLabel = Color.parseColor("#111113"),   // Always ink on glow in both modes
        error = Color.parseColor("#E06C58"),
        success = Color.parseColor("#5CA87B"),
        shadowColor = Color.TRANSPARENT
    )

    fun palette(context: Context): NativePalette {
        val uiMode = context.resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK
        return if (uiMode == Configuration.UI_MODE_NIGHT_YES) Dark else Light
    }

    // Radius scale (dp) — hard rule: nothing between 8dp and 24dp
    object Radius {
        const val PROGRESS = 4
        const val RIBBON = 8
        const val TILE = 24
        const val PANEL = 26
        const val HERO_PANEL = 28
        const val FULL = 9999
    }

    // Spacing scale (dp)
    object Space {
        const val PAGE_HERO = 20
        const val PAGE_LIST = 16
        const val PANEL_GAP = 14
        const val PANEL_GAP_TIGHT = 12
        const val PANEL_PAD_H = 18
        const val PANEL_PAD_V = 16
        const val ROW = 54
        const val ROW_TWO_LINE = 66
        const val SINGLE_ROW_PANEL = 72
        const val TOOLBAR_CIRCLE = 44
        const val TAB_BAR_HEIGHT = 62
        const val PRIMARY_BUTTON_HEIGHT = 50
        const val SEGMENT_HEIGHT = 34
        const val ROW_DIVIDER_INSET = 60
        const val BOTTOM_SCROLL_CLEARANCE = 112
    }

    // Typography roles (sp)
    object Type {
        const val HERO_FIGURE = 72f
        const val HERO_UNIT = 29f
        const val PANEL_FIGURE = 52f
        const val PANEL_UNIT = 22f
        const val TILE_FIGURE = 34f
        const val TILE_UNIT = 16f
        const val LARGE_TITLE = 34f
        const val STATEMENT = 20f
        const val ROW_TITLE = 17f
        const val EYEBROW = 17f
        const val LABEL = 15f
        const val SUBLINE = 15f
        const val STAMP_LABEL = 13f
        const val SEGMENT = 13f
        const val CAPTION = 12f
        const val TAB_LABEL = 10f

        val regular: Typeface = Typeface.create("sans-serif", Typeface.NORMAL)
        val medium: Typeface = Typeface.create("sans-serif-medium", Typeface.NORMAL)
        val semibold: Typeface = Typeface.create("sans-serif-medium", Typeface.BOLD)
        val bold: Typeface = Typeface.create("sans-serif", Typeface.BOLD)
    }
}
