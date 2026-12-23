package com.drivemate.app.ui.theme

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color

/** DriveMate colours, from the screen concepts (Night Blue and Day). */
@Immutable
data class DmColors(
    val ground: Color,
    val surface: Color,
    val surfaceLine: Color,
    val text: Color,
    val textMuted: Color,
    val brand: Color,          // turn card, primary buttons
    val onBrand: Color,
    val route: Color,
    val trafficSlow: Color,
    val trafficStopped: Color,
    val danger: Color,         // End button, over-limit speed
    val ok: Color,
)

val NightBlue = DmColors(
    ground = Color(0xFF08111F),
    surface = Color(0xFF0F1E33),
    surfaceLine = Color(0xFF1E3352),
    text = Color(0xFFEAF1FF),
    textMuted = Color(0xFFA9BCD8),
    brand = Color(0xFF1F3A5F),
    onBrand = Color.White,
    route = Color(0xFF3D8BFF),
    trafficSlow = Color(0xFFF0A020),
    trafficStopped = Color(0xFFB3261E),
    danger = Color(0xFFC9343A),
    ok = Color(0xFF7FE0A8),
)

val Day = DmColors(
    ground = Color(0xFFEEF2F8),
    surface = Color.White,
    surfaceLine = Color(0xFFC9D5E4),
    text = Color(0xFF0B1B33),
    textMuted = Color(0xFF4A5B75),
    brand = Color(0xFF1F3A5F),
    onBrand = Color.White,
    route = Color(0xFF2F7BFF),
    trafficSlow = Color(0xFFF0A020),
    trafficStopped = Color(0xFFB3261E),
    danger = Color(0xFFC9343A),
    ok = Color(0xFF1E7A45),
)

/** UK road-number chip colours, as on road signs. */
object RoadSign {
    val motorway = Color(0xFF0B3C9A)
    val primaryGreen = Color(0xFF006B3F)
    val primaryYellow = Color(0xFFFFD200)
    val limitRing = Color(0xFFD7261E)
}

/** Driver's choice in Settings. Auto: Day map from sunrise to sunset where the car is (worked out offline). */
enum class ThemeChoice { Day, Night, Auto }

val LocalDmColors = staticCompositionLocalOf { NightBlue }

@Composable
fun DriveMateTheme(choice: ThemeChoice = ThemeChoice.Auto, daylight: Boolean? = null, content: @Composable () -> Unit) {
    val night = when (choice) {
        ThemeChoice.Day -> false
        ThemeChoice.Night -> true
        ThemeChoice.Auto -> daylight?.not() ?: isSystemInDarkTheme()
    }
    val c = if (night) NightBlue else Day
    val scheme = if (night) {
        darkColorScheme(primary = c.brand, background = c.ground, surface = c.surface, onBackground = c.text, onSurface = c.text)
    } else {
        lightColorScheme(primary = c.brand, background = c.ground, surface = c.surface, onBackground = c.text, onSurface = c.text)
    }
    androidx.compose.runtime.CompositionLocalProvider(LocalDmColors provides c) {
        MaterialTheme(colorScheme = scheme, content = content)
    }
}
