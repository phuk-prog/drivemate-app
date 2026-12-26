package com.drivemate.app.ui.theme

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color

/**
 * The colours of one look (Redesign Guide v1.0, section 2). [Brand] holds the exact colours; here are the shades of them that can be
 * read as words on this look's cards, because amber or mint words on white cannot. ThemeContrastTest holds every pair to it.
 */
@Immutable
data class DmColors(
    val ground: Color,
    /** Cards. */
    val surface: Color,
    /** What is docked at the bottom of the screen, over the map. */
    val sheet: Color,
    val surfaceLine: Color,
    val text: Color,
    val textMuted: Color,
    val brand: Color,          // turn card
    val onBrand: Color,
    /** Buttons that do the main thing, and what is chosen of a few. */
    val action: Color,
    val onAction: Color,
    /** The route, switches that are on, words to tap. */
    val route: Color,
    val onRoute: Color,
    val trafficSlow: Color,
    val trafficStopped: Color,
    val danger: Color,         // End button, over-limit speed
    /** Words for clear and ready, caution and cost, stop, and work or an added stop. */
    val ok: Color,
    val caution: Color,
    val alarm: Color,
    val violet: Color,
    val dark: Boolean,
    /** The map's colours that go with it. */
    val map: com.drivemate.app.map.MapEngine.Look,
)

val NightBlue = DmColors(
    ground = Brand.Midnight,
    surface = Brand.Sapphire,
    sheet = Brand.Midnight.copy(alpha = 0.96f),
    surfaceLine = Color(0xFF3557A5),
    text = Brand.IceWhite,
    textMuted = Color(0xFFC7D2E8),
    brand = Brand.Sapphire,
    onBrand = Color.White,
    action = Brand.Cobalt,
    onAction = Color.White,
    route = Brand.CyanGlow,
    onRoute = Brand.Midnight,
    trafficSlow = Brand.Amber,
    trafficStopped = Brand.Coral,
    danger = Color(0xFFDC2626),
    ok = Color(0xFF34D399),
    caution = Color(0xFFFBBF24),
    alarm = Color(0xFFFCA5A5),
    violet = Color(0xFFC4B5FD),
    dark = true, map = com.drivemate.app.map.MapEngine.Look.Night,
)

/** Night on true black: a screen that can switch black off saves power and does not glow in a dark car. The cards stay a shade up. */
val Black = NightBlue.copy(ground = Color.Black, surface = Brand.Slate, sheet = Color.Black, surfaceLine = Color(0xFF334155), textMuted = Color(0xFFB6C2D2),
    map = com.drivemate.app.map.MapEngine.Look.Black)

val Day = DmColors(
    ground = Brand.IceWhite,
    surface = Color.White,
    sheet = Color.White.copy(alpha = 0.96f),
    surfaceLine = Color(0xFFCBD5E1),
    text = Brand.Slate,
    textMuted = Color(0xFF475569),
    brand = Brand.Sapphire,
    onBrand = Color.White,
    action = Brand.Cobalt,
    onAction = Color.White,
    route = Brand.Cobalt,
    onRoute = Color.White,
    trafficSlow = Brand.Amber,
    trafficStopped = Brand.Coral,
    danger = Color(0xFFDC2626),
    ok = Color(0xFF047857),
    caution = Color(0xFF9A4A06),
    alarm = Color(0xFFB91C1C),
    violet = Color(0xFF6D28D9),
    dark = false, map = com.drivemate.app.map.MapEngine.Look.Day,
)

/** Day for bright sunshine: pure black on solid white, and deeper colours. */
val Sun = Day.copy(ground = Color.White, sheet = Color.White, surfaceLine = Color(0xFF7588A3), text = Color.Black, textMuted = Color(0xFF1E293B),
    route = Color(0xFF1E40AF), action = Color(0xFF1E40AF), ok = Color(0xFF065F46), caution = Color(0xFF78350F), alarm = Color(0xFF991B1B), violet = Color(0xFF5B21B6),
    map = com.drivemate.app.map.MapEngine.Look.Sun)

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
        darkColorScheme(primary = c.route, onPrimary = c.onRoute, background = c.ground, surface = c.surface, onBackground = c.text, onSurface = c.text,
            onSurfaceVariant = c.textMuted, surfaceContainer = c.surface, surfaceContainerHigh = c.surface, surfaceContainerHighest = c.surface)
    } else {
        lightColorScheme(primary = c.route, onPrimary = c.onRoute, background = c.ground, surface = c.surface, onBackground = c.text, onSurface = c.text,
            onSurfaceVariant = c.textMuted, surfaceContainer = c.surface, surfaceContainerHigh = c.surface, surfaceContainerHighest = c.surface)
    }
    androidx.compose.runtime.CompositionLocalProvider(LocalDmColors provides c) {
        MaterialTheme(colorScheme = scheme, content = content)
    }
}
