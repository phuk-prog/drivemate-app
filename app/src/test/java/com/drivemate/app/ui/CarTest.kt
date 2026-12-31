package com.drivemate.app.ui
import androidx.car.app.navigation.model.Maneuver as CM
import com.drivemate.app.car.CarIcons
import com.drivemate.app.engine.Navigation.Maneuver as M
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
@org.robolectric.annotation.GraphicsMode(org.robolectric.annotation.GraphicsMode.Mode.NATIVE)
@RunWith(RobolectricTestRunner::class)
@Config(application = ScreenTestApp::class, sdk = [34])
class CarTest {
    private fun step(t: M, deg: Double, exit: Int, ring: Double, text: String) = com.drivemate.app.engine.Navigation.Step(t, exit, "Mill Lane", "", com.drivemate.app.engine.Navigation.RefStyle.None, "", text, emptyList(), emptyList(), deg, 100.0, ringExitDeg = ring)
    /** What the car itself is told of each turn: some draw their own arrow from it, behind the wheel. */
    @Test fun every_turn_is_named_right_for_the_car_and_is_taken_by_it() {
        val want = mapOf(M.Depart to CM.TYPE_DEPART, M.Continue to CM.TYPE_STRAIGHT, M.SlightLeft to CM.TYPE_TURN_SLIGHT_LEFT, M.SlightRight to CM.TYPE_TURN_SLIGHT_RIGHT, M.Left to CM.TYPE_TURN_NORMAL_LEFT, M.Right to CM.TYPE_TURN_NORMAL_RIGHT,
            M.SharpLeft to CM.TYPE_TURN_SHARP_LEFT, M.SharpRight to CM.TYPE_TURN_SHARP_RIGHT, M.UTurn to CM.TYPE_U_TURN_RIGHT, M.KeepLeft to CM.TYPE_KEEP_LEFT, M.KeepRight to CM.TYPE_KEEP_RIGHT,
            M.Roundabout to CM.TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE, M.MiniRoundabout to CM.TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE, M.ExitLeft to CM.TYPE_OFF_RAMP_SLIGHT_LEFT, M.ExitRight to CM.TYPE_OFF_RAMP_SLIGHT_RIGHT,
            M.Join to CM.TYPE_MERGE_SIDE_UNSPECIFIED, M.Arrive to CM.TYPE_DESTINATION)
        assertEquals(M.entries.toSet(), want.keys)
        for (t in M.entries) for ((deg, exit, ring) in listOf(Triple(0.0, 0, -1.0), Triple(-90.0, 1, 270.0), Triple(178.0, 4, 179.0))) {
            val s = step(t, deg, exit, ring, "x")
            val type = CarIcons.type(s)
            assertEquals("$t", want[t], type)
            val m = CM.Builder(type).setIcon(CarIcons.maneuver(t, deg, exit)) // the library refuses what does not go together
            if (type == CM.TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE) { if (exit > 0) m.setRoundaboutExitNumber(exit); m.setRoundaboutExitAngle(CarIcons.roundBy(s)) }
            m.build()
        }
        assertEquals(CM.TYPE_ROUNDABOUT_EXIT_CW, CarIcons.type(step(M.Roundabout, 20.0, 0, -1.0, "Leave the roundabout onto X")))
    }

    /** British roundabouts go round clockwise: a left is a quarter of the way, straight on half, right three quarters, and back all of it. */
    @Test fun how_far_round_a_roundabout() {
        for ((out, by) in listOf(270.0 to 90, 0.0 to 180, 90.0 to 270, 178.0 to 358, 180.0 to 360, 181.0 to 360)) assertEquals("way out at $out", by, CarIcons.roundBy(step(M.Roundabout, 0.0, 1, out, "x")))
        assertEquals("a mini-roundabout has only its turn", 90, CarIcons.roundBy(step(M.MiniRoundabout, -90.0, 0, -1.0, "x")))
    }

    @Test fun car_sheet() {
        val out = android.graphics.Bitmap.createBitmap(1400, 400, android.graphics.Bitmap.Config.ARGB_8888)
        val c = android.graphics.Canvas(out); c.drawColor(0xFF10306B.toInt())
        val degs = mapOf(M.Left to -90.0, M.Right to 90.0, M.SlightLeft to -40.0, M.SharpRight to 140.0, M.Roundabout to 90.0, M.MiniRoundabout to -90.0)
        M.entries.forEachIndexed { i, t -> c.drawBitmap(CarIcons.maneuver(t, degs[t] ?: 0.0, 0, if (t == M.Roundabout) listOf(270.0, 0.0, 90.0) else emptyList(), "x on the left").icon!!.bitmap!!, null, android.graphics.Rect(i % 14 * 100, i / 14 * 110, i % 14 * 100 + 90, i / 14 * 110 + 90), null) }
        val b = androidx.car.app.navigation.model.Step.Builder("x")
        val two = com.drivemate.app.engine.Navigation.Step(M.ExitLeft, 0, "", "", com.drivemate.app.engine.Navigation.RefStyle.None, "", "x", listOf("slight_left", "slight_left;through", "through", "right"), listOf(true, true, false, false), 0.0, 1.0, laneFollow = listOf("slight_left", "slight_left", "", ""), laneBest = listOf(true, false, false, false))
        CarIcons.addLanes(b, two)
        val lanes = androidx.car.app.navigation.model.Step.Builder("x").also { CarIcons.addLanes(it, two) }.build().lanes
        assertEquals(listOf(listOf(true), listOf(false, true), listOf(false), listOf(false)), lanes.map { l -> l.directions.map { it.isRecommended } })
        val f = b.javaClass.declaredFields.first { it.name == "mLanesImage" }.apply { isAccessible = true }.get(b) as androidx.car.app.model.CarIcon
        c.drawBitmap(f.icon!!.bitmap!!, 10f, 250f, null)
        shot("car.png").outputStream().use { out.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it) }
    }
}
