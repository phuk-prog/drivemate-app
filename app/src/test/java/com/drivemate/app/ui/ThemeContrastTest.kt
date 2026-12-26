package com.drivemate.app.ui

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.compositeOver
import androidx.compose.ui.graphics.luminance
import com.drivemate.app.ui.theme.Black
import com.drivemate.app.ui.theme.Brand
import com.drivemate.app.ui.theme.Day
import com.drivemate.app.ui.theme.DmColors
import com.drivemate.app.ui.theme.NightBlue
import com.drivemate.app.ui.theme.Sun
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** Every pair of colours the screens put together can be read: 4.5 to 1 for words, 3 to 1 for shapes. */
class ThemeContrastTest {
    private val looks = mapOf("Day" to Day, "Night Blue" to NightBlue, "True Black" to Black, "Bright Sun" to Sun)

    private fun contrast(a: Color, b: Color): Double {
        val x = a.luminance() + 0.05
        val y = b.luminance() + 0.05
        return maxOf(x, y) / minOf(x, y).toDouble()
    }
    private fun words(what: String, ink: Color, on: Color, least: Double = 4.5) = contrast(ink, on).let { assertTrue("$what: %.2f".format(it), it >= least) }

    /** A docked sheet lets a little of the map through: at its worst, black or white under it. */
    private fun DmColors.grounds() = mapOf("ground" to ground, "card" to surface, "sheet on dark" to sheet.compositeOver(Color.Black), "sheet on light" to sheet.compositeOver(Color.White))

    @Test fun words_can_be_read() {
        for ((name, c) in looks) for ((where, on) in c.grounds()) {
            for ((what, ink) in mapOf("text" to c.text, "muted" to c.textMuted, "tap" to c.route, "ok" to c.ok, "caution" to c.caution, "alarm" to c.alarm, "violet" to c.violet))
                words("$name: $what on $where", ink, on)
        }
    }

    @Test fun words_on_colours_can_be_read() {
        for ((name, c) in looks) {
            words("$name: main button", c.onAction, c.action)
            words("$name: turn card", c.onBrand, c.brand)
            words("$name: end button", Color.White, c.danger)
            words("$name: quiet button", c.text, c.surfaceLine)
            words("$name: a switch that is on", c.onRoute, c.route, 3.0)
            words("$name: a switch that is on, on its card", c.route, c.surface, 3.0)
        }
    }

    @Test fun the_guides_colours_are_exact() {
        assertEquals(Color(0xFFF8FAFC), Day.ground)
        assertEquals(Color(0xFF0F172A), Day.text)
        assertEquals(Color(0xFF0B132B), NightBlue.ground)
        assertEquals(Color(0xFF0F2B6B), NightBlue.surface)
        assertEquals(Color(0xFF22D3EE), NightBlue.route)
        assertEquals(Color.Black, Black.ground)
        assertEquals(Color(0xFF0F172A), Black.surface)
        assertEquals("solid in the sun", 1f, Sun.sheet.alpha, 0f)
        assertEquals(Color.Black, Sun.text)
        assertEquals(Brand.Cobalt, Day.route)
    }
}
