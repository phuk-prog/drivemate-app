package com.drivemate.app.ui
import android.graphics.Bitmap
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Navigation.Maneuver as M
import com.drivemate.app.engine.Navigation.RefStyle as R
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.ThemeChoice
import java.io.File
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w790dp-h1500dp-xhdpi")
class BigCardTest {
    @get:Rule val rule = createComposeRule()
    private fun st(t: M, text: String, ref: String, arrows: List<String>, use: List<Boolean>, follow: List<String>, br: List<Double> = emptyList(), j: String = "", tow: String = "", deg: Double = -8.0, rs: R = R.Primary, exit: Int = 0, arms: List<Double> = emptyList(), ring: Double = -1.0) =
        Navigation.Step(t, exit, ref, ref, rs, tow, text, arrows, use, deg, 1000.0, junction = j, branches = br, laneFollow = follow, laneBest = use, ringArmsDeg = arms, ringExitDeg = ring)
    private fun state(to: Double) = Navigation.State(active = true, stepIndex = 1, toStepM = to, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 70,
        remainingM = 6600.0, remainingS = 620.0, offRoute = false, rerouted = false, arrived = false, roadName = "", roadRef = "M60", roadRefStyle = R.Motorway, say = emptyList(), snappedLat = 53.4, snappedLon = -2.2, alongM = 0.0, onRoute = true, laneRangeM = 1000.0)
    /** Every card whole, with its words; and a picture of them all to look at. */
    @Test fun sheet() {
        val T = true; val F = false
        val cards = listOf(
            "exit left, 1 of 4" to st(M.ExitLeft, "At junction 1, take the exit", "A5145", listOf("slight_left", "through", "through", "through"), listOf(T, F, F, F), listOf("slight_left", "", "", ""), j = "1", tow = "Didsbury"),
            "exit left, 2 of 4" to st(M.ExitLeft, "At junction 1, take the exit", "A5145", listOf("slight_left", "slight_left;through", "through", "through"), listOf(T, T, F, F), listOf("slight_left", "slight_left", "", ""), j = "1", tow = "Didsbury"),
            "exit right, 1 of 3" to st(M.ExitRight, "Take the exit on the right", "A34", listOf("through", "through", "slight_right"), listOf(F, F, T), listOf("", "", "slight_right"), deg = 8.0, tow = "Wilmslow"),
            "keep right, 2 of 4" to st(M.KeepRight, "Keep right towards Leeds", "M62", listOf("slight_left", "slight_left", "slight_right", "slight_right"), listOf(F, F, T, T), listOf("", "", "slight_right", "slight_right"), br = listOf(10.0, -8.0), deg = 10.0, rs = R.Motorway, tow = "Leeds"),
            "three ways" to st(M.KeepLeft, "Keep left", "A6", emptyList(), emptyList(), emptyList(), br = listOf(-30.0, 5.0, 40.0), deg = -30.0),
            "big roundabout" to st(M.Roundabout, "At the roundabout, take the 4th exit", "A57", emptyList(), emptyList(), emptyList(), exit = 4, deg = 60.0, arms = listOf(230.0, 285.0, 340.0, 60.0, 130.0), ring = 60.0),
        )
        rule.setContent { DriveMateTheme(ThemeChoice.Day) {
            Column(Modifier.fillMaxSize().background(Color.White).padding(10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                for (row in cards.chunked(2)) Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    for ((n, s) in row) Column(Modifier.width(380.dp)) {
                        Text(n, fontSize = 13.sp, color = Color.Black)
                        GuidancePanel(DriveController.Ui(state = state(300.0), steps = listOf(s, s), speedMph = 65), state(300.0), s, null, "", DriveStage.Near, Modifier, RoundedCornerShape(14.dp), PaddingValues(0.dp))
                    }
                }
            }
        } }
        rule.waitForIdle()
        rule.cutTexts().let { org.junit.Assert.assertTrue(it.joinToString("; "), it.isEmpty()) }
        shot("big.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }
}
