package com.drivemate.app.ui

import android.graphics.Bitmap
import android.graphics.Canvas
import android.view.LayoutInflater
import android.view.View
import android.widget.TextView
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asAndroidBitmap
import androidx.compose.ui.test.captureToImage
import androidx.compose.ui.test.junit4.v2.createComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.onRoot
import androidx.compose.ui.unit.dp
import com.drivemate.app.R
import com.drivemate.app.data.Ready
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Navigation.Maneuver
import com.drivemate.app.engine.Navigation.RefStyle
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.DriveMateTheme
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.ThemeChoice
import java.io.File
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.RuntimeEnvironment
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(application = ScreenTestApp::class, sdk = [34], qualifiers = "w412dp-h915dp-420dpi")
class CalmDriveTest {
    @get:Rule val rule = createComposeRule()
    private val right = Navigation.Step(Maneuver.Right, 0, "Wellington Road", "A6", RefStyle.Primary, "", "Turn right onto Wellington Road", emptyList(), emptyList(), -15.0, 1000.0)
    private val state = Navigation.State(active = true, stepIndex = 1, toStepM = 220.0, thenIndex = -1, roundaboutExitsPassed = 0, speedLimitMph = 30, remainingM = 9_000.0, remainingS = 1_100.0,
        offRoute = false, rerouted = false, arrived = false, roadName = "Greek Street", roadRef = "", roadRefStyle = RefStyle.Other, say = emptyList(), snappedLat = 53.4, snappedLon = -2.1, alongM = 480.0, onRoute = true, laneRangeM = 1600.0)
    private fun save(shot: String, b: Bitmap) = shot("b18-$shot.png").outputStream().use { b.compress(Bitmap.CompressFormat.PNG, 100, it) }
    private fun show(ui: DriveController.Ui, w: Int, h: Int, shot: String) {
        rule.setContent { DriveMateTheme(ThemeChoice.Day) { Box(Modifier.size(w.dp, h.dp)) { DriveLayout(ui, "Mum", 0L, {}, true, {}, null, { emptyList() }, { null }, follow = {}, showRoute = {}) { } } } }
        rule.waitForIdle(); save(shot, rule.onRoot().captureToImage().asAndroidBitmap())
        rule.assertNoSidewaysOverflow(shot)
    }
    @Test fun quiet() { show(DriveController.Ui(state = state.copy(toStepM = 20_000.0, quietS = 1080.0, speedLimitMph = 70, remainingS = 3000.0), steps = listOf(right, right), speedMph = 68), 412, 915, "quiet"); rule.onNodeWithText("Nothing to do for 18 min").assertExists() }
    @Test fun ready() {
        rule.setContent { DriveMateTheme(ThemeChoice.Night) { Column(Modifier.width(380.dp).background(LocalDmColors.current.surface).padding(12.dp)) {
            ReadyCard(listOf(Ready.Item("Part of this way is closed now, and no other was found", 0), Ready.Item("The phone is at 14%. Plug it in for this drive", 1), Ready.Item("To pay: Mersey Gateway", 1), Ready.Item("Over two hours of driving: plan a stop on the way", 2))) } } }
        rule.waitForIdle(); save("ready", rule.onRoot().captureToImage().asAndroidBitmap())
    }
    @Test fun widget() {
        val c = RuntimeEnvironment.getApplication()
        val v = LayoutInflater.from(c).inflate(R.layout.widget_leave, null)
        v.findViewById<TextView>(R.id.widget_top).text = "Leave tomorrow 07:40"; v.findViewById<TextView>(R.id.widget_under).text = "for Manchester Airport, by the usual traffic"
        val d = c.resources.displayMetrics.density
        v.measure(View.MeasureSpec.makeMeasureSpec((250 * d).toInt(), View.MeasureSpec.EXACTLY), View.MeasureSpec.makeMeasureSpec((110 * d).toInt(), View.MeasureSpec.EXACTLY)); v.layout(0, 0, v.measuredWidth, v.measuredHeight)
        val b = Bitmap.createBitmap(v.width, v.height, Bitmap.Config.ARGB_8888); v.draw(Canvas(b)); save("widget", b)
    }
}
