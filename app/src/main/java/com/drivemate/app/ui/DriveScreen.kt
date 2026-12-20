package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.remember
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.Navigation
import com.drivemate.app.map.DriveMap
import com.drivemate.app.map.MapEngine
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.NightBlue
import com.drivemate.app.ui.theme.RoadSign
import java.time.LocalTime
import java.time.format.DateTimeFormatter
import kotlin.math.roundToInt

/** Road number chip in UK sign colours. */
@Composable
fun RoadChip(ref: String, style: Navigation.RefStyle, fontSize: Int = 19) {
    if (ref.isEmpty()) return
    val (bg, fg) = when (style) {
        Navigation.RefStyle.Motorway -> RoadSign.motorway to Color.White
        Navigation.RefStyle.Primary -> RoadSign.primaryGreen to RoadSign.primaryYellow
        else -> Color.White to Color(0xFF111111)
    }
    Box(
        Modifier
            .background(bg, RoundedCornerShape(5.dp))
            .border(2.dp, if (style == Navigation.RefStyle.Other) Color(0xFF111111) else Color.White, RoundedCornerShape(5.dp))
            .padding(horizontal = 7.dp, vertical = 1.dp),
    ) { Text(ref, color = fg, fontSize = fontSize.sp, fontWeight = FontWeight.Bold) }
}

@Composable
fun LimitSign(mph: Int, size: Int = 70) {
    Box(
        Modifier
            .size(size.dp)
            .background(Color.White, CircleShape)
            .border((size / 9).dp, RoadSign.limitRing, CircleShape),
        contentAlignment = Alignment.Center,
    ) { Text("$mph", color = Color(0xFF111111), fontSize = (size * 0.42).sp, fontWeight = FontWeight.Bold) }
}

@Composable
fun DriveScreen(
    ui: DriveController.Ui, destinationName: String, nowMs: Long, map: MapEngine, onEnd: () -> Unit,
    onParking: (() -> Unit)? = null,
) {
    val c = LocalDmColors.current
    val s = ui.state
    val step = s?.stepIndex?.takeIf { it >= 0 && it < ui.steps.size }?.let { ui.steps[it] }
    val then = s?.thenIndex?.takeIf { it >= 0 && it < ui.steps.size }?.let { ui.steps[it] }
    // The map fills the screen; the cards sit on top of it. The car is drawn
    // two-thirds of the way down, above the speed and arrival bars.
    // Cards report where they are, so map labels are not hidden under them.
    val boxes = remember { mutableStateMapOf<String, Rect>() }
    val keep = boxes.values.flatMap { listOf(it.left, it.top, it.right, it.bottom) }.toFloatArray()
    Box(Modifier.fillMaxSize().background(c.ground)) {
        DriveMap(map, night = c == NightBlue, centerY = 0.66f, modifier = Modifier.fillMaxSize(), keepClear = keep)
        DriveCards(ui, s, step, then, destinationName, nowMs, onEnd, onParking) { key, r -> boxes[key] = r }
    }
}

private fun Modifier.reportBox(key: String, report: (String, Rect) -> Unit) =
    onGloballyPositioned { report(key, it.boundsInRoot()) }

@Composable
private fun DriveCards(
    ui: DriveController.Ui,
    s: Navigation.State?,
    step: Navigation.Step?,
    then: Navigation.Step?,
    destinationName: String,
    nowMs: Long,
    onEnd: () -> Unit,
    onParking: (() -> Unit)?,
    report: (String, Rect) -> Unit,
) {
    val c = LocalDmColors.current
    Column(
        Modifier
            .fillMaxSize()
            .safeDrawingPadding()
            .padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        // ---- turn card
        Column(
            Modifier
                .fillMaxWidth()
                .reportBox("turn", report)
                .background(c.brand, RoundedCornerShape(22.dp))
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            if (s == null || step == null) {
                Text(if (s?.arrived == true) "You have arrived" else "Finding your position…", color = c.onBrand, fontSize = 28.sp, fontWeight = FontWeight.Bold)
            } else if (s.arrived) {
                Text("You have arrived", color = c.onBrand, fontSize = 34.sp, fontWeight = FontWeight.Bold)
                Text(destinationName, color = c.onBrand, fontSize = 18.sp)
            } else {
                // Distance along the route to this decision, never to the following one.
                val motorway = s.roadRefStyle == Navigation.RefStyle.Motorway
                val laneRangeM = when {
                    motorway -> 1609.344 // one mile
                    s.speedLimitMph >= 50 -> 804.672 // half a mile
                    else -> 274.32 // 300 yards
                }
                val approaching = s.onRoute && !s.offRoute && s.toStepM > 0.0 && s.toStepM <= laneRangeM
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                    ManeuverIcon(step.type, step.turnDeg, c.onBrand, 68.dp, step.text, step.ringArmsDeg, step.ringExitDeg)
                    Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                        val d = Engine.displayDistance(s.toStepM)
                        Row(verticalAlignment = Alignment.Bottom) {
                            Text(d.value, color = c.onBrand, fontSize = 54.sp, fontWeight = FontWeight.Bold)
                            Text(" ${d.unit}", color = c.onBrand, fontSize = 28.sp, fontWeight = FontWeight.SemiBold, modifier = Modifier.padding(bottom = 6.dp))
                        }
                        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            RoadChip(step.ref, step.refStyle)
                            val exit = step.type == Navigation.Maneuver.ExitLeft || step.type == Navigation.Maneuver.ExitRight
                            val label = when {
                                step.type == Navigation.Maneuver.Roundabout && step.roundaboutExit > 0 -> "${ordinal(step.roundaboutExit)} exit"
                                step.type == Navigation.Maneuver.Continue && step.road == step.ref -> "Continue ahead"
                                exit && step.junction.isNotEmpty() -> "Exit at junction ${step.junction}"
                                exit -> "Take the exit"
                                step.towards.isNotEmpty() -> step.towards
                                step.road != step.ref -> step.road
                                else -> ""
                            }
                            Text(label, color = c.onBrand, fontSize = 19.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                        }
                    }
                }
                val fastExit = step.type == Navigation.Maneuver.ExitLeft || step.type == Navigation.Maneuver.ExitRight ||
                    ((step.type == Navigation.Maneuver.KeepLeft || step.type == Navigation.Maneuver.KeepRight) && step.junction.isNotEmpty())
                if (fastExit && (step.towards.isNotEmpty() || step.junction.isNotEmpty())) {
                    // As on the blue (motorway) or green (primary) sign: junction number, then where it goes.
                    val signBg = if (s.roadRefStyle == Navigation.RefStyle.Motorway) RoadSign.motorway else RoadSign.primaryGreen
                    Row(
                        Modifier.fillMaxWidth().background(signBg, RoundedCornerShape(10.dp)).border(2.dp, Color.White, RoundedCornerShape(10.dp))
                            .padding(horizontal = 10.dp, vertical = 8.dp),
                        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp),
                    ) {
                        if (step.junction.isNotEmpty()) {
                            Box(Modifier.background(Color.Black, RoundedCornerShape(4.dp)).padding(horizontal = 7.dp, vertical = 2.dp)) {
                                Text(step.junction, color = Color.White, fontSize = 18.sp, fontWeight = FontWeight.Bold)
                            }
                        }
                        Text(
                            step.towards.ifEmpty { step.road }, color = if (signBg == RoadSign.primaryGreen) RoadSign.primaryYellow else Color.White,
                            fontSize = 17.sp, fontWeight = FontWeight.Bold, maxLines = 2, overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
                // The exit counter only at the roundabout itself (on it, or about to enter).
                if (step.type == Navigation.Maneuver.Roundabout && step.roundaboutExit > 0 && s.toStepM <= 150.0) {
                    Row(
                        Modifier.fillMaxWidth().background(Color(0x5904122A), RoundedCornerShape(12.dp)).padding(8.dp),
                        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Text("Exit", color = c.onBrand, fontSize = 14.sp, modifier = Modifier.weight(1f))
                        for (n in 1..step.roundaboutExit) {
                            val passed = n <= s.roundaboutExitsPassed
                            val ours = n == step.roundaboutExit
                            Box(
                                Modifier.size(34.dp).background(if (ours) Color.White else Color.Transparent, CircleShape)
                                    .border(2.dp, if (passed) Color(0x66FFFFFF) else Color.White, CircleShape),
                                contentAlignment = Alignment.Center,
                            ) { Text("$n", color = if (ours) c.brand else if (passed) Color(0x99FFFFFF) else Color.White, fontSize = 16.sp, fontWeight = FontWeight.Bold) }
                        }
                    }
                } else if (approaching && step.laneArrows.isNotEmpty()) {
                    Row(
                        Modifier.fillMaxWidth().background(Color(0x5904122A), RoundedCornerShape(12.dp)).padding(8.dp),
                        horizontalArrangement = Arrangement.spacedBy(6.dp, Alignment.CenterHorizontally),
                    ) {
                        step.laneArrows.forEachIndexed { i, a ->
                            val use = step.laneUse.getOrElse(i) { false }
                            Box(
                                Modifier.size(44.dp).background(if (use) Color.White else Color.Transparent, RoundedCornerShape(8.dp)),
                                contentAlignment = Alignment.Center,
                            ) {
                                LaneArrow(a, use, c.brand, Color(0xFF9DBCF2), straight = step.type == Navigation.Maneuver.Continue)
                            }
                        }
                    }
                }
            }
        }
        // ---- then / status line
        when {
            s != null && nowMs < ui.newRouteUntil -> StatusLine("New route", c.text)
            s?.offRoute == true -> StatusLine("Finding a new route…", c.trafficSlow)
            then != null && s?.arrived != true -> {
                val d = Engine.displayDistance(s!!.thenGapM)
                val what = when {
                    then.type == Navigation.Maneuver.Roundabout && then.roundaboutExit > 0 ->
                        "${ordinal(then.roundaboutExit)} exit" + (then.ref.ifEmpty { then.road }.let { if (it.isEmpty()) "" else " \u00B7 $it" })
                    else -> then.text
                }
                Row(
                    Modifier.reportBox("then", report).background(c.surface, RoundedCornerShape(14.dp)).padding(horizontal = 12.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    Text("Then in ${d.value} ${d.unit}", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
                    ManeuverIcon(then.type, then.turnDeg, c.text, 30.dp, then.text, then.ringArmsDeg, then.ringExitDeg)
                    Text(what, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
        }
        if (ui.gpsLost) StatusLine("No GPS signal: estimating your position", c.trafficSlow)
        if (s?.arrived == true && onParking != null) {
            Button(
                onClick = onParking, modifier = Modifier.heightIn(min = 52.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand),
            ) { Text("Parking near here", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
        }

        Spacer(Modifier.weight(1f))
        // ---- speed and limit
        Row(verticalAlignment = Alignment.CenterVertically) {
            val limit = s?.speedLimitMph ?: 0
            if (limit > 0) LimitSign(limit)
            Box(
                Modifier.padding(start = if (limit > 0) 0.dp else 0.dp)
                    .background(if (ui.overLimit) RoadSign.limitRing else c.surface, RoundedCornerShape(16.dp))
                    .padding(horizontal = 16.dp, vertical = 6.dp),
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Text("${ui.speedMph}", color = if (ui.overLimit) Color.White else c.text, fontSize = 32.sp, fontWeight = FontWeight.Bold)
                    Text("mph", color = if (ui.overLimit) Color.White else c.textMuted, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                }
            }
            Spacer(Modifier.weight(1f))
            if (s != null && (s.roadRef.isNotEmpty() || s.roadName.isNotEmpty())) {
                Row(
                    Modifier.background(c.surface, RoundedCornerShape(14.dp)).padding(horizontal = 10.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    RoadChip(s.roadRef, s.roadRefStyle, 15)
                    Text(s.roadName, color = c.textMuted, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
        }
        // ---- arrival bar
        Row(
            Modifier.fillMaxWidth().reportBox("arrival", report).background(c.surface, RoundedCornerShape(20.dp)).padding(14.dp),
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            // With live traffic (online), the delay ahead is added.
            val secs = (s?.remainingS ?: 0.0) + (ui.trafficDelayS ?: 0.0)
            val eta = LocalTime.now().plusSeconds(secs.toLong()).format(DateTimeFormatter.ofPattern("HH:mm"))
            Column {
                Text(eta, color = c.text, fontSize = 32.sp, fontWeight = FontWeight.Bold)
                Text("arrive", color = c.textMuted, fontSize = 12.sp)
            }
            Column(Modifier.weight(1f)) {
                val mins = (secs / 60).roundToInt()
                val d = Engine.displayDistance(s?.remainingM ?: 0.0)
                Text("${if (mins < 60) "$mins min" else "${mins / 60} h ${"%02d".format(mins % 60)}"} · ${d.value} ${d.unit}", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                val delay = ui.trafficDelayS
                val status = when {
                    delay == null -> "Offline route"
                    delay >= 60 -> "Traffic +${(delay / 60).roundToInt()} min"
                    else -> "Traffic clear"
                }
                Text(
                    "$status · $destinationName", color = if (delay != null && delay >= 300) c.trafficSlow else c.textMuted,
                    fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis,
                )
            }
            Button(onClick = onEnd, colors = ButtonDefaults.buttonColors(containerColor = c.danger, contentColor = Color.White), modifier = Modifier.heightIn(min = 48.dp)) {
                Text("End", fontWeight = FontWeight.Bold)
            }
        }
    }
}

@Composable
private fun StatusLine(text: String, color: Color) {
    val c = LocalDmColors.current
    Text(
        text, color = color, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis,
        modifier = Modifier.background(c.surface, RoundedCornerShape(14.dp)).padding(horizontal = 14.dp, vertical = 8.dp),
    )
}

private fun ordinal(n: Int): String {
    val t = n % 100
    val suffix = if (t in 11..13) "th" else when (n % 10) { 1 -> "st"; 2 -> "nd"; 3 -> "rd"; else -> "th" }
    return "$n$suffix"
}
