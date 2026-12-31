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
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w1130dp-h1500dp-160dpi")
class CardsTest {
    @get:Rule val rule = createComposeRule()
    private fun st(t: M, text: String, road: String = "", ref: String = "", rs: R = R.None, deg: Double = 0.0, exit: Int = 0, arms: List<Double> = emptyList(), ring: Double = -1.0, tow: String = "", j: String = "", br: List<Double> = emptyList()) =
        Navigation.Step(t, exit, road, ref, rs, tow, text, emptyList(), emptyList(), deg, 1000.0, junction = j, ringArmsDeg = arms, ringExitDeg = ring, branches = br)
    private fun state(to: Double, ref: String = "", rs: R = R.None) = Navigation.State(active = true, stepIndex = 1, toStepM = to, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 30,
        remainingM = 6600.0, remainingS = 620.0, offRoute = false, rerouted = false, arrived = false, roadName = "Station Road", roadRef = ref, roadRefStyle = rs, say = emptyList(), snappedLat = 53.4, snappedLon = -2.2, alongM = 0.0, onRoute = true, laneRangeM = 1000.0)
    private data class C(val n: String, val s: Navigation.Step, val at: Navigation.State, val v: Int = 30)
    /** Every card whole, with its words; and a picture of them all to look at. */
    @Test fun sheet() {
        val mw = state(700.0, "M60", R.Motorway)
        val cards = listOf(
            C("1 straight on", st(M.Continue, "Continue onto High Street", "High Street"), state(90.0)),
            C("2 bear left", st(M.SlightLeft, "Bear left onto Church Lane", "Church Lane", deg = -38.0), state(90.0)),
            C("2 bear right", st(M.SlightRight, "Bear right onto the A6", "A6", "A6", R.Primary, deg = 38.0), state(90.0)),
            C("left", st(M.Left, "Turn left onto Mill Lane", "Mill Lane", deg = -90.0), state(90.0)),
            C("2nd left", st(M.Left, "Turn left onto Mill Lane", "Mill Lane", deg = -90.0), state(90.0).copy(roadsBefore = 1)),
            C("3rd right", st(M.Right, "Turn right onto Mill Lane", "Mill Lane", deg = 90.0), state(140.0).copy(roadsBefore = 2)),
            C("right", st(M.Right, "Turn right onto Mill Lane", "Mill Lane", deg = 90.0), state(90.0)),
            C("3 sharp left", st(M.SharpLeft, "Take the sharp left onto Hill Road", "Hill Road", deg = -140.0), state(90.0)),
            C("3 sharp right", st(M.SharpRight, "Take the sharp right onto Hill Road", "Hill Road", deg = 140.0), state(90.0)),
            C("4 u-turn", st(M.UTurn, "Make a U-turn", "Wellington Road", "A6", R.Primary, deg = 178.0), state(90.0)),
            C("5 keep left, town", st(M.KeepLeft, "Keep left onto the A626", "A626", "A626", R.Primary, deg = -18.0, br = listOf(-18.0, 20.0)), state(90.0)),
            C("5 keep right, motorway", st(M.KeepRight, "Keep right towards M62 Leeds", "M62", "M62", R.Motorway, deg = 10.0, tow = "M62 Leeds", br = listOf(10.0, -8.0)), mw, 68),
            C("6 roundabout 1st", st(M.Roundabout, "At the roundabout, take the 1st exit", "Carrs Road", exit = 1, deg = -90.0, arms = listOf(270.0, 0.0, 90.0), ring = 270.0), state(90.0)),
            C("6 roundabout 3rd", st(M.Roundabout, "At the roundabout, take the 3rd exit", "Hollywood Way", "A560", R.Primary, exit = 3, deg = 90.0, arms = listOf(270.0, 0.0, 90.0), ring = 90.0), state(90.0)),
            C("6 roundabout, back", st(M.Roundabout, "At the roundabout, take the 4th exit", "Station Road", exit = 4, deg = 178.0, arms = listOf(270.0, 0.0, 90.0, 178.0), ring = 178.0), state(90.0)),
            C("7 mini straight on", st(M.MiniRoundabout, "At the mini-roundabout, go straight on onto Prestbury Road", "Prestbury Road", deg = 5.0), state(90.0)),
            C("7 mini left", st(M.MiniRoundabout, "At the mini-roundabout, turn left onto Prestbury Road", "Prestbury Road", deg = -80.0), state(90.0)),
            C("7 mini turn back", st(M.MiniRoundabout, "At the mini-roundabout, turn back", "Prestbury Road", deg = 175.0), state(90.0)),
            C("8 motorway exit far", st(M.ExitLeft, "At junction 1, take the exit towards A5145", "A5145", "A5145", R.Primary, deg = -8.0, tow = "A5145 Didsbury", j = "1"), state(1500.0, "M60", R.Motorway), 68),
            C("8 motorway exit near", st(M.ExitLeft, "At junction 1, take the exit towards A5145", "A5145", "A5145", R.Primary, deg = -8.0, tow = "A5145 Didsbury", j = "1"), mw, 68),
            C("8 exit on the right", st(M.ExitRight, "Take the exit on the right onto the A34", "A34", "A34", R.Primary, deg = 8.0), state(400.0, "A555", R.Primary), 58),
            C("9 join motorway", st(M.Join, "Join the M60", "M60", "M60", R.Motorway, deg = 5.0), state(300.0), 50),
            C("10 arrive left", st(M.Arrive, "You have arrived. Your destination is on the left"), state(90.0)),
        )
        rule.setContent { DriveMateTheme(ThemeChoice.Day) {
            Column(Modifier.fillMaxSize().background(Color.White).padding(10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                for (row in cards.chunked(3)) Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    for (c in row) Column(Modifier.width(360.dp)) {
                        Text(c.n, fontSize = 13.sp, color = Color.Black)
                        GuidancePanel(DriveController.Ui(state = c.at, steps = listOf(st(M.Depart, ""), c.s), speedMph = c.v), c.at, c.s, null, "2 Mill Street", DriveStage.Near, Modifier, RoundedCornerShape(14.dp), PaddingValues(0.dp))
                    }
                }
            }
        } }
        rule.waitForIdle()
        rule.cutTexts().let { org.junit.Assert.assertTrue(it.joinToString("; "), it.isEmpty()) }
        shot("cards.png").outputStream().use { rule.onRoot().captureToImage().asAndroidBitmap().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }
}
