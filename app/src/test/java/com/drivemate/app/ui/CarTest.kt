package com.drivemate.app.ui
import androidx.car.app.navigation.model.Maneuver as CM
import com.drivemate.app.car.CarIcons
import com.drivemate.app.engine.Navigation.Maneuver as M
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
@org.robolectric.annotation.GraphicsMode(org.robolectric.annotation.GraphicsMode.Mode.NATIVE)
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class CarTest {
    private fun step(t: M, deg: Double, exit: Int, ring: Double, text: String) = com.drivemate.app.engine.Navigation.Step(t, exit, "Mill Lane", "", com.drivemate.app.engine.Navigation.RefStyle.None, "", text, emptyList(), emptyList(), deg, 100.0, ringExitDeg = ring)
    @Test fun every_type() {
        val screen = com.drivemate.app.car.NavScreen::class.java.getDeclaredMethod("carStep", com.drivemate.app.engine.Navigation.Step::class.java, Boolean::class.java, Int::class.java)
        println("CARM " + screen)
        for (t in M.entries) for ((deg, exit, ring, text) in listOf(listOf(0.0, 0, -1.0, "x"), listOf(-90.0, 1, 270.0, "x"), listOf(178.0, 4, 179.0, "x"), listOf(20.0, 0, -1.0, "Leave the roundabout onto X"))) {
            val s = step(t, deg as Double, exit as Int, ring as Double, text as String)
            val type = CarIcons.type(s)
            println("CAR " + t + " " + deg + " type " + type + " " + runCatching {
                val m = CM.Builder(type).setIcon(CarIcons.maneuver(t, deg, exit))
                if (type == CM.TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE) { if (exit > 0) m.setRoundaboutExitNumber(exit); m.setRoundaboutExitAngle(CarIcons.roundBy(s)) }
                m.build() }.fold({ "ok " + it.roundaboutExitNumber + " " + it.roundaboutExitAngle }, { "THROWS " + it }))
        }
    }

    @Test fun car_sheet() {
        val out = android.graphics.Bitmap.createBitmap(1400, 400, android.graphics.Bitmap.Config.ARGB_8888)
        val c = android.graphics.Canvas(out); c.drawColor(0xFF10306B.toInt())
        val degs = mapOf(M.Left to -90.0, M.Right to 90.0, M.SlightLeft to -40.0, M.SharpRight to 140.0, M.Roundabout to 90.0, M.MiniRoundabout to -90.0)
        M.entries.forEachIndexed { i, t -> c.drawBitmap(CarIcons.maneuver(t, degs[t] ?: 0.0, 0, if (t == M.Roundabout) listOf(270.0, 0.0, 90.0) else emptyList(), "x on the left").icon!!.bitmap!!, null, android.graphics.Rect(i % 14 * 100, i / 14 * 110, i % 14 * 100 + 90, i / 14 * 110 + 90), null) }
        val b = androidx.car.app.navigation.model.Step.Builder("x")
        CarIcons.addLanes(b, com.drivemate.app.engine.Navigation.Step(M.ExitLeft, 0, "", "", com.drivemate.app.engine.Navigation.RefStyle.None, "", "x", listOf("slight_left", "slight_left;through", "through", "right"), listOf(true, true, false, false), 0.0, 1.0, laneFollow = listOf("slight_left", "slight_left", "", ""), laneBest = listOf(true, false, false, false)))
        val f = b.javaClass.declaredFields.first { it.name == "mLanesImage" }.apply { isAccessible = true }.get(b) as androidx.car.app.model.CarIcon
        c.drawBitmap(f.icon!!.bitmap!!, 10f, 250f, null)
        shot("car.png").outputStream().use { out.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it) }
    }
}
