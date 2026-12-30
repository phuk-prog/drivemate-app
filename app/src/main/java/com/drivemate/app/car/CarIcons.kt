package com.drivemate.app.car

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import androidx.car.app.model.CarIcon
import androidx.car.app.navigation.model.Lane
import androidx.car.app.navigation.model.LaneDirection
import androidx.car.app.navigation.model.Step
import com.drivemate.app.engine.Navigation
import androidx.core.graphics.drawable.IconCompat
import com.drivemate.app.engine.Navigation.Maneuver

/** Turn arrows for the car screen, drawn in code (white on transparent; the car tints them). */
object CarIcons {
    fun addLanes(builder: Step.Builder, step: Navigation.Step) {
        val count = step.laneArrows.size
        if (count !in 2..8 || count != step.laneUse.size || !step.laneUse.any { it }) return
        val bitmap = Bitmap.createBitmap(count * 60, 74, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply { strokeWidth = 5f; strokeCap = Paint.Cap.ROUND }
        step.laneArrows.forEachIndexed { index, arrows ->
            val lane = Lane.Builder()
            val use = step.laneUse[index]
            val x = index * 60f + 30f
            val parts = arrows.split(';').distinct()
            val follow = step.laneFollow.getOrElse(index) { "" }
            val best = step.laneBest.getOrElse(index) { use }
            fun selected(a: String) = use && (parts.size == 1 || a == follow)
            // As on the phone: the lanes to use are cyan, the best of them brightest.
            paint.color = if (best) 0xFF22D3EE.toInt() else if (use) 0xFF9BE4F1.toInt() else 0xBB0B1B45.toInt()
            canvas.drawRoundRect(x - 28, 2f, x + 28, 72f, 8f, 8f, paint)
            val ways = ArrayList<Pair<Double, Int>>()
            for (a in parts.sortedBy { selected(it) }) {
                val (shape, angle) = when (a) {
                    "left" -> LaneDirection.SHAPE_NORMAL_LEFT to -90f
                    "right" -> LaneDirection.SHAPE_NORMAL_RIGHT to 90f
                    "slight_left" -> LaneDirection.SHAPE_SLIGHT_LEFT to -40f
                    "slight_right" -> LaneDirection.SHAPE_SLIGHT_RIGHT to 40f
                    "sharp_left" -> LaneDirection.SHAPE_SHARP_LEFT to -130f
                    "sharp_right" -> LaneDirection.SHAPE_SHARP_RIGHT to 130f
                    "through", "none" -> LaneDirection.SHAPE_STRAIGHT to 0f
                    else -> LaneDirection.SHAPE_UNKNOWN to 0f
                }
                lane.addDirection(LaneDirection.create(shape, selected(a)))
                if (shape == LaneDirection.SHAPE_UNKNOWN) continue
                ways += angle.toDouble() to (if (selected(a)) 0xFF06182C else if (use) 0xFF4C7F8E else 0xFF91A6C8).toInt()
            }
            canvas.save()
            canvas.translate(x - 23f, 8f)
            if (ways.isNotEmpty()) com.drivemate.app.ui.TurnArt.lane(canvas, 46f, 58f, ways)
            canvas.restore()
            builder.addLane(lane.build())
        }
        builder.setLanesImage(CarIcon.Builder(IconCompat.createWithBitmap(bitmap)).build())
    }

    /** [turnDeg]: a roundabout's way out, or the turn's own angle. */
    fun maneuver(type: Maneuver, turnDeg: Double, exit: Int, arms: List<Double> = emptyList(), text: String = ""): CarIcon {
        val size = 160
        val b = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888)
        com.drivemate.app.ui.TurnArt.step(Canvas(b), size.toFloat(), Color.WHITE, type, turnDeg, text, arms)
        return CarIcon.Builder(IconCompat.createWithBitmap(b)).build()
    }

    /**
     * The same for a step. A roundabout goes with the angle to go round by: the library stops the app when the kind that wants an exit's
     * number has none, and a mini-roundabout never has one.
     */
    fun type(st: Navigation.Step): Int = when {
        st.type != Maneuver.Roundabout && st.type != Maneuver.MiniRoundabout -> type(st.type)
        st.text.startsWith("Leave the roundabout") -> androidx.car.app.navigation.model.Maneuver.TYPE_ROUNDABOUT_EXIT_CW
        st.text.startsWith("Enter the roundabout") -> androidx.car.app.navigation.model.Maneuver.TYPE_ROUNDABOUT_ENTER_CW
        else -> androidx.car.app.navigation.model.Maneuver.TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW_WITH_ANGLE
    }

    /** How far to go round, in degrees clockwise from the way in: a left is about 90, straight on 180, and back the way it came 360, not 0. */
    fun roundBy(st: Navigation.Step): Int {
        val out = if (st.type == Maneuver.Roundabout && st.ringExitDeg >= 0) st.ringExitDeg else st.turnDeg
        val by = Math.round(((out - 180.0) % 360 + 360) % 360).toInt()
        return if (by < 15) 360 else by
    }

    /** The car library's maneuver type for ours (UK: roundabouts clockwise, U-turns to the right). */
    fun type(t: Maneuver): Int = when (t) {
        Maneuver.Depart -> androidx.car.app.navigation.model.Maneuver.TYPE_DEPART
        Maneuver.Continue -> androidx.car.app.navigation.model.Maneuver.TYPE_STRAIGHT
        Maneuver.SlightLeft -> androidx.car.app.navigation.model.Maneuver.TYPE_TURN_SLIGHT_LEFT
        Maneuver.SlightRight -> androidx.car.app.navigation.model.Maneuver.TYPE_TURN_SLIGHT_RIGHT
        Maneuver.Left -> androidx.car.app.navigation.model.Maneuver.TYPE_TURN_NORMAL_LEFT
        Maneuver.Right -> androidx.car.app.navigation.model.Maneuver.TYPE_TURN_NORMAL_RIGHT
        Maneuver.SharpLeft -> androidx.car.app.navigation.model.Maneuver.TYPE_TURN_SHARP_LEFT
        Maneuver.SharpRight -> androidx.car.app.navigation.model.Maneuver.TYPE_TURN_SHARP_RIGHT
        Maneuver.UTurn -> androidx.car.app.navigation.model.Maneuver.TYPE_U_TURN_RIGHT
        Maneuver.KeepLeft -> androidx.car.app.navigation.model.Maneuver.TYPE_KEEP_LEFT
        Maneuver.KeepRight -> androidx.car.app.navigation.model.Maneuver.TYPE_KEEP_RIGHT
        Maneuver.Roundabout, Maneuver.MiniRoundabout -> androidx.car.app.navigation.model.Maneuver.TYPE_ROUNDABOUT_ENTER_AND_EXIT_CW
        Maneuver.ExitLeft -> androidx.car.app.navigation.model.Maneuver.TYPE_OFF_RAMP_SLIGHT_LEFT
        Maneuver.ExitRight -> androidx.car.app.navigation.model.Maneuver.TYPE_OFF_RAMP_SLIGHT_RIGHT
        Maneuver.Join -> androidx.car.app.navigation.model.Maneuver.TYPE_MERGE_SIDE_UNSPECIFIED
        Maneuver.Arrive -> androidx.car.app.navigation.model.Maneuver.TYPE_DESTINATION
    }
}
