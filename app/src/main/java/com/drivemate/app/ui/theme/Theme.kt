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
    val dark: Boolean,
    /** The map's colours that go with it. */
    val map: com.drivemate.app.map.MapEngine.Look,
)

val NightBlue = DmColors(
    ground = Color(0xFF08111F),
    surface = Color(0xFF0F1E33),
    surfaceLine = Color(0xFF35527D),
    text = Color(0xFFEAF1FF),
    textMuted = Color(0xFFA9BCD8),
    brand = Color(0xFF1F3A5F),
    onBrand = Color.White,
    route = Color(0xFF3D8BFF),
    trafficSlow = Color(0xFFF0A020),
    trafficStopped = Color(0xFFB3261E),
    danger = Color(0xFFC9343A),
    ok = Color(0xFF7FE0A8),
    dark = true, map = com.drivemate.app.map.MapEngine.Look.Night,
)

/** Night on true black: a screen that can switch black off saves power and does not glow in a dark car. */
val Black = NightBlue.copy(ground = Color.Black, surface = Color(0xFF0A0F18), surfaceLine = Color(0xFF2C4468), brand = Color(0xFF152A47), map = com.drivemate.app.map.MapEngine.Look.Black)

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
    dark = false, map = com.drivemate.app.map.MapEngine.Look.Day,
)

/** Day for bright sunshine: black on white, and darker blues. */
val Sun = Day.copy(ground = Color.White, surfaceLine = Color(0xFF5B6B82), text = Color.Black, textMuted = Color(0xFF26344A), brand = Color(0xFF0B2350), route = Color(0xFF0B57E3), map = com.drivemate.app.map.MapEngine.Look.Sun)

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
fun DriveMateTheme(choice: ThemeChoice = ThemeChoice.Auto, daylight: Boolean? = null, /** Night on true black. */ black: Boolean = false, /** The sun is on the screen. */ sunny: Boolean = false, content: @Composable () -> Unit) {
    val night = when (choice) {
        ThemeChoice.Day -> false
        ThemeChoice.Night -> true
        ThemeChoice.Auto -> daylight?.not() ?: isSystemInDarkTheme()
    }
    val c = if (night) (if (black) Black else NightBlue) else if (sunny) Sun else Day
    val scheme = if (night) {
        darkColorScheme(primary = c.brand, background = c.ground, surface = c.surface, onBackground = c.text, onSurface = c.text)
    } else {
        lightColorScheme(primary = c.brand, background = c.ground, surface = c.surface, onBackground = c.text, onSurface = c.text)
    }
    androidx.compose.runtime.CompositionLocalProvider(LocalDmColors provides c) {
        MaterialTheme(colorScheme = scheme, content = content)
    }
}
