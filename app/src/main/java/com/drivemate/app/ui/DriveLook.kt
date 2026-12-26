package com.drivemate.app.ui

import android.app.Activity
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalView
import androidx.core.view.WindowCompat
import com.drivemate.app.map.MapEngine
import com.drivemate.app.ui.theme.Brand

/** The turn card's and the trip bar's colours: dark in every theme, so that they are the same thing by day and by night (Redesign Guide 3.3). */
internal class DriveLook(
    /** The turn card, from left to right. */
    val card: List<Color>,
    /** The strip along the card's lower edge: the turn after, and the lanes. */
    val strip: Color,
    val bar: Color, val barLine: Color,
) {
    /** Words on all of them: what matters, and what is beside it. */
    val ink = Color.White
    val quiet = Color(0xFFC7D7F2)
    /** Lanes to use, and what is left of the way to the turn. */
    val glow = Brand.CyanGlow
    val brush get() = Brush.horizontalGradient(card)

    companion object {
        private val Blue = DriveLook(listOf(Brand.Sapphire, Color(0xFF1B40A6)), Color(0xFF0B1B45), Color(0xFF0B1A42), Color(0xFF2A4687))
        /** Bright sun: one deep colour, nothing lighter to wash out. */
        private val Sun = DriveLook(listOf(Color(0xFF0A1F52), Brand.Sapphire), Color(0xFF06112E), Color(0xFF06112E), Color(0xFF06112E))
        /** Black glass stays off; the card is a step above it. */
        private val Black = DriveLook(listOf(Brand.Slate, Brand.Slate), Color(0xFF060A14), Color.Black, Color(0xFF26344F))

        fun of(map: MapEngine.Look) = when (map) {
            MapEngine.Look.Black -> Black
            MapEngine.Look.Sun -> Sun
            else -> Blue
        }
    }
}

/** While this is on the screen the clock and the phone's own keys are light: what is behind them is dark, by day as well. */
@Composable
internal fun LightBarIcons() {
    val window = (LocalContext.current as? Activity)?.window
    val view = LocalView.current
    DisposableEffect(window, view) {
        val bars = window?.let { WindowCompat.getInsetsController(it, view) }
        val clock = bars?.isAppearanceLightStatusBars
        val keys = bars?.isAppearanceLightNavigationBars
        bars?.isAppearanceLightStatusBars = false
        bars?.isAppearanceLightNavigationBars = false
        onDispose {
            if (clock != null) bars.isAppearanceLightStatusBars = clock
            if (keys != null) bars.isAppearanceLightNavigationBars = keys
        }
    }
}
