package com.drivemate.app.ui.theme

import androidx.compose.ui.graphics.Color

/** DriveMate's own colours, each with one meaning (Redesign Guide v1.0, December 2026, section 2). */
object Brand {
    /** The brand: the turn card, dark surfaces. */
    val Sapphire = Color(0xFF0F2B6B)
    /** The route by day, what is switched on, search. */
    val Cobalt = Color(0xFF1D4ED8)
    /** Lanes to use, the bar that counts down to the turn. */
    val Cyan = Color(0xFF06B6D4)
    /** The same on dark: the route at night. */
    val CyanGlow = Color(0xFF22D3EE)
    /** Go, clear, ready; charging. */
    val Emerald = Color(0xFF10B981)
    val EmeraldDeep = Color(0xFF059669)
    /** Caution and cost: cameras, slow traffic, tolls; fuel. */
    val Amber = Color(0xFFF59E0B)
    /** Work, parking, added stops, sound. */
    val Violet = Color(0xFF7C3AED)
    /** Stop, limits, heavy delay. Nothing else. */
    val Coral = Color(0xFFEF4444)

    val IceWhite = Color(0xFFF8FAFC)
    val Slate = Color(0xFF0F172A)
    val Midnight = Color(0xFF0B132B)
}
