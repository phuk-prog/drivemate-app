package com.drivemate.app.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.MPS_PER_MPH
import com.drivemate.app.engine.Navigation
import kotlinx.coroutines.delay

/**
 * How near the next turn is, and with it how much there is to look at. Far off the turn's card is small and the map large; on the way in
 * the turn, its lanes and a picture of a hard junction; at the turn itself the arrow and the distance are at their largest, and whatever
 * is not about the turn is gone.
 */
internal enum class DriveStage(val icon: Dp, val figures: TextUnit, val line: TextUnit) {
    Far(54.dp, 34.sp, 38.sp), Near(68.dp, 42.sp, 46.sp), Turn(84.dp, 54.sp, 58.sp)
}

/** Without a stop on the way it only goes forward: [stopped] is a car that waits at the turn, which has time for the buttons again. */
internal fun stageOf(s: Navigation.State?, speedMps: Double, stopped: Boolean): DriveStage = when {
    s == null || s.arrived || s.offRoute || s.turnRound || s.stepIndex < 0 -> DriveStage.Near
    s.toStepM > maxOf(1609.0, speedMps * 45) && s.passIndex < 0 -> DriveStage.Far
    !stopped && s.onRoute && s.toStepM < (speedMps * 5).coerceIn(45.0, 160.0) -> DriveStage.Turn
    else -> DriveStage.Near
}

/** The stage now. [on]: the driver wants the screen to change; if not it is always the middle one. */
@Composable
internal fun rememberStage(on: Boolean, s: Navigation.State?, speedMph: Int): DriveStage {
    var stopped by remember { mutableStateOf(true) }
    val moving = speedMph >= 6
    // Creeping up in a queue must not make the buttons come and go.
    LaunchedEffect(moving) { if (moving) stopped = false else { delay(3000); stopped = true } }
    return if (on) stageOf(s, speedMph * MPS_PER_MPH, stopped) else DriveStage.Near
}
