package com.drivemate.app.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.compose.ui.unit.dp
import com.drivemate.app.data.RouteCharge
import com.drivemate.app.data.RouteLimit
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.Vehicle
import com.drivemate.app.data.VehicleKind
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode
import java.io.File

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class VehicleTest {
    @get:Rule val rule = createComposeRule()

    @Test fun in_words() {
        assertEquals("4.5 m (14'9\")", Vehicle.metresText(4.5))
        assertEquals("1.98 m (6'6\")", Vehicle.metresText(1.9812))
        assertEquals("7.5 t", Vehicle.tonnesText(7.5))
        assertEquals("London £12.50", RouteCharge("London", 1250, 1250, false, "").text)
        assertEquals("Tunnel £1.55 to £4.20", RouteCharge("Tunnel", 155, 420, false, "").text)
        assertEquals("Bridge: there is a charge", RouteCharge("Bridge", -1, -1, false, "").text)
        assertEquals("Glasgow: your vehicle is not allowed in", RouteCharge("Glasgow", 0, 0, true, "").text)
        assertEquals("Weight limit 7.5 t, except for access", RouteLimit('T', 7.5, true, 10.0).text)
        assertEquals("Height limit 3.8 m (12'5\")", RouteLimit('H', 3.8, false, 10.0).text)
    }

    @Test fun kept_and_read_again() {
        val v = Vehicle(VehicleKind.Lorry, heightM = 4.2, weightT = 18.0, clean = false, avoidZones = true)
        assertEquals(v, Vehicle.fromJson(v.toJson()))
        assertTrue("an electric car is always clean", Vehicle(VehicleKind.Electric, clean = false).isClean)
    }

    @Test fun choose_it_and_its_size() {
        var v by mutableStateOf(Vehicle())
        rule.setContent { DriveMateTheme(ThemeChoice.Night) { Column(Modifier.width(412.dp).verticalScroll(rememberScrollState())) { VehicleSection(v) { v = it } } } }
        assertEquals("a car is not asked for its height", 0, rule.onAllNodesWithText("Height").fetchSemanticsNodes().size)
        rule.onNodeWithText("Van").performScrollTo().performClick()
        assertEquals(Vehicle(VehicleKind.Van), v)
        rule.onAllNodesWithText("More")[0].performScrollTo().performClick()
        assertEquals(2.65, v.heightM, 1e-9)
        rule.onNodeWithText("Keep out of paid zones").performScrollTo().performClick()
        assertTrue(v.avoidZones)
        System.getenv("DM_SHOTS")?.let { d -> File(d, "vehicle.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it) } }
        rule.assertNoSidewaysOverflow("vehicle")
    }
}
