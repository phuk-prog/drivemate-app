package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.offset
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
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.setValue
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import com.drivemate.app.engine.Search
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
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
fun LimitSign(mph: Int, size: Int = 70, modifier: Modifier = Modifier) {
    Box(
        modifier
            .size(size.dp)
            .background(Color.White, CircleShape)
            .border((size / 9).dp, RoadSign.limitRing, CircleShape),
        contentAlignment = Alignment.Center,
    ) { Text("$mph", color = Color(0xFF111111), fontSize = (size * 0.42).sp, fontWeight = FontWeight.Bold) }
}

@Composable
fun DriveScreen(
    ui: DriveController.Ui, destinationName: String, nowMs: Long, map: MapEngine, onEnd: () -> Unit,
    voiceOn: Boolean, toggleVoice: () -> Unit, routePoints: () -> DoubleArray,
    onParking: (() -> Unit)? = null,
    searchStops: (String) -> List<Search.Result> = { emptyList() },
    onAddStop: (Search.Result) -> String? = { null },
) {
    val c = LocalDmColors.current
    val s = ui.state
    val step = s?.stepIndex?.takeIf { it >= 0 && it < ui.steps.size }?.let { ui.steps[it] }
    val then = s?.thenIndex?.takeIf { it >= 0 && it < ui.steps.size }?.let { ui.steps[it] }
    // The map fills the screen; the cards sit on top of it. The car is drawn
    // two-thirds of the way down, above the speed and arrival bars.
    // Cards report where they are, so map labels are not hidden under them.
    val boxes = remember { mutableStateMapOf<String, Rect>() }
    val keep = boxes.filterKeys { it != "then" || then != null }.values.flatMap { listOf(it.left, it.top, it.right, it.bottom) }.toFloatArray()
    Box(Modifier.fillMaxSize().background(c.ground)) {
        DriveMap(map, night = c == NightBlue, centerY = 0.72f, modifier = Modifier.fillMaxSize(), keepClear = keep)
        Box(Modifier.fillMaxWidth().background(Color(0xE609192F)).statusBarsPadding())
        // A19: road name under the car marker (the car sits at 72% of the height).
        if (s != null && !s.arrived && !s.offRoute && s.roadName.isNotBlank()) {
            BoxWithConstraints(Modifier.fillMaxSize()) {
                Box(
                    Modifier.align(Alignment.TopCenter).offset(y = maxHeight * 0.745f)
                        .background(c.surface, RoundedCornerShape(8.dp)).padding(horizontal = 8.dp, vertical = 3.dp),
                ) { Text(s.roadName, color = c.text, fontSize = 13.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis) }
            }
        }
        val overview = remember { mutableStateOf(false) }
        val tripSheet = remember { mutableStateOf(false) }
        val stopSearch = remember { mutableStateOf(false) }
        DriveCards(ui, s, step, then, destinationName, nowMs, onParking, overview.value,
            { stopSearch.value = false; tripSheet.value = true },
            { stopSearch.value = true; tripSheet.value = true }) { key, r -> boxes[key] = r }
        if (tripSheet.value) TripSheet(destinationName, onEnd, { tripSheet.value = false }, stopSearch.value, searchStops, onAddStop)
        DisposableEffect(map) { onDispose { if (overview.value) map.follow() } }
        LaunchedEffect(overview.value, s?.stepIndex, s?.offRoute, s?.rerouted) {
            if (overview.value) {
                if (s?.offRoute == true || s?.rerouted == true) {
                    overview.value = false
                } else {
                    map.showRoutes(listOf(routePoints()), 0.36f, 0.25f)
                    kotlinx.coroutines.delay(8000)
                    overview.value = false
                }
                map.follow()
            }
        }
        // A12: compass at the top left; tap to return the map to follow the car.
        Box(
            Modifier.align(Alignment.TopStart).padding(start = 12.dp, top = 56.dp).size(44.dp)
                .background(c.surface, CircleShape).clickable { map.follow() },
            contentAlignment = Alignment.Center,
        ) { Text("N", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.Bold) }
        // A11: round icon buttons stacked on the right, Waze style.
        Column(
            Modifier.align(Alignment.CenterEnd).padding(end = 12.dp).reportBox("tools") { k, r -> boxes[k] = r },
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            val roundButton = Modifier.size(52.dp).background(c.surface, CircleShape)
            Box(roundButton.clickable(onClick = toggleVoice), contentAlignment = Alignment.Center) {
                Text(if (voiceOn) "Mute" else "Unmute", color = c.text, fontSize = 11.sp, fontWeight = FontWeight.SemiBold)
            }
            Box(roundButton.clickable {
                overview.value = !overview.value
                if (!overview.value) map.follow()
            }, contentAlignment = Alignment.Center) {
                Text(if (overview.value) "Recentre" else "Overview", color = c.text, fontSize = 11.sp, fontWeight = FontWeight.SemiBold)
            }
        }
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
    onParking: (() -> Unit)?,
    overview: Boolean,
    onBadge: () -> Unit,
    onSearch: () -> Unit,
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
        // A2: lane strip above the turn card, Waze style (lit lane white, others grey).
        if (s != null && step != null && !s.arrived && !s.offRoute && s.showLanes(ui.gpsLost) && step.laneArrows.isNotEmpty()) {
            Row(
                Modifier.fillMaxWidth().background(Color.Black, RoundedCornerShape(12.dp)).padding(6.dp),
                horizontalArrangement = Arrangement.spacedBy(6.dp, Alignment.CenterHorizontally),
            ) {
                step.laneArrows.forEachIndexed { i, a ->
                    val use = step.laneUse.getOrElse(i) { false }
                    Box(Modifier.size(40.dp), contentAlignment = Alignment.Center) {
                        LaneArrow(a, use, Color.White, Color(0xFF555555), straight = step.type == Navigation.Maneuver.Continue)
                    }
                }
            }
        }
        // ---- turn card
        Column(
            Modifier
                .fillMaxWidth()
                .reportBox("turn", report)
                .background(c.brand, RoundedCornerShape(22.dp))
                .padding(12.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            if (s == null || step == null) {
                Text(if (s?.arrived == true) "You have arrived" else "Finding your position…", color = c.onBrand, fontSize = 28.sp, fontWeight = FontWeight.Bold)
            } else if (s.offRoute && !s.arrived) {
                Text("Finding a new route…", color = c.onBrand, fontSize = 24.sp, fontWeight = FontWeight.Bold)
            } else if (s.arrived) {
                Text("You have arrived", color = c.onBrand, fontSize = 34.sp, fontWeight = FontWeight.Bold)
                Text(destinationName, color = c.onBrand, fontSize = 18.sp)
                ui.actualS?.let { actual ->
                    if (ui.plannedS > 0.0) Text(
                        "Planned ${durationText(ui.plannedS)} · Took ${durationText(actual)}" +
                            (if (ui.routeChanged) " · Rerouted" else ""),
                        color = c.onBrand, fontSize = 15.sp,
                    )
                }
            } else {
                // Distance along the route to this decision, never to the following one.
                val motorway = s.roadRefStyle == Navigation.RefStyle.Motorway
                val laneRangeM = s.laneRangeM
                val exit = step.type == Navigation.Maneuver.ExitLeft || step.type == Navigation.Maneuver.ExitRight
                val keep = step.type == Navigation.Maneuver.KeepLeft || step.type == Navigation.Maneuver.KeepRight
                val ring = step.type == Navigation.Maneuver.Roundabout
                val cruise = motorway && s.toStepM > laneRangeM && s.roadRef.isNotBlank() && (exit || keep || step.type == Navigation.Maneuver.Continue)
                val road = step.road.takeUnless { it == step.ref || it == "Junction ${step.junction}" }.orEmpty()
                val sign = step.towards.ifBlank { road }
                val junction = if (step.junction.isBlank()) "" else " at J${step.junction}"
                val action = when {
                    cruise -> "Continue on ${s.roadRef}"
                    exit -> (if (s.roadRef.isBlank()) "Take exit" else "Leave ${s.roadRef}") + junction
                    keep -> (if (step.type == Navigation.Maneuver.KeepLeft) "Keep left" else "Keep right") + junction
                    // A3/A15: the exit number shows as a ring badge, not as text.
                    ring && step.roundaboutExit > 0 -> ""
                    ring -> when {
                        step.text.startsWith("Enter") -> "Enter roundabout"
                        step.text.startsWith("Leave") -> "Leave roundabout"
                        kotlin.math.abs(step.turnDeg) >= 150 -> "Go all the way round"
                        step.turnDeg > 35 -> "Exit right"
                        step.turnDeg < -35 -> "Exit left"
                        else -> "Ahead at roundabout"
                    }
                    step.type == Navigation.Maneuver.Continue -> "Continue ahead"
                    else -> ""
                }
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    if (ring && step.roundaboutExit > 0) {
                        Box(
                            Modifier.size(56.dp).border(4.dp, c.onBrand, CircleShape),
                            contentAlignment = Alignment.Center,
                        ) { Text("${step.roundaboutExit}", color = c.onBrand, fontSize = 24.sp, fontWeight = FontWeight.Bold) }
                    } else {
                        ManeuverIcon(if (cruise) Navigation.Maneuver.Continue else step.type, if (cruise) 0.0 else step.turnDeg,
                            c.onBrand, if (cruise) 48.dp else 60.dp, step.text, step.ringArmsDeg, step.ringExitDeg)
                    }
                    Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                        val dText = turnDistanceText(s.toStepM) // yards below one mile, feet for the last 0.1 mile (C2)
                        Text(dText, color = c.onBrand, fontSize = if (cruise || dText.substringBefore(' ').length >= 4) 36.sp else 42.sp,
                            fontWeight = FontWeight.Bold, maxLines = 1)
                        if (action.isNotBlank()) Text(action, color = c.onBrand, fontSize = 19.sp, fontWeight = FontWeight.Bold)
                        if (!cruise) {
                            val label = when {
                                ring -> road.ifBlank { sign }
                                exit || keep -> road
                                step.type == Navigation.Maneuver.Arrive -> destinationName
                                else -> road.ifBlank { step.towards }
                            }
                            if (step.ref.isNotBlank() || label.isNotBlank() || action.isBlank()) {
                                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                    RoadChip(step.ref, step.refStyle, 17)
                                    val detail = if (step.ref.isBlank() && label.isBlank()) step.text else label
                                    if (detail.isNotBlank()) Text(detail, color = c.onBrand, fontSize = 17.sp,
                                        fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis)
                                }
                            }
                        }
                    }
                }
            }
        }
        // ---- then / status line
        when {
            s != null && nowMs < ui.newRouteUntil -> StatusLine("New route", c.text)
            s?.offRoute == true -> Unit
            // C4: the arrival is not a next turn, so it is not shown here (the bottom bar shows it).
            then != null && s?.arrived != true && then.type != Navigation.Maneuver.Arrive -> {
                // C1: arrow and distance only, like Waze's then-line; the full text stays on the main card.
                // A22: slim strip, like Waze's then-line.
                Row(
                    Modifier.reportBox("then", report).fillMaxWidth().background(c.surface, RoundedCornerShape(10.dp)).padding(horizontal = 10.dp, vertical = 6.dp),
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text("Then", color = c.textMuted, fontSize = 13.sp)
                    ManeuverIcon(then.type, then.turnDeg, c.text, 22.dp, then.text, then.ringArmsDeg, then.ringExitDeg)
                    Text(turnDistanceText(s!!.thenGapM), color = c.text, fontSize = 14.sp, fontWeight = FontWeight.SemiBold,
                        maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
                }
            }
        }
        if (s != null && step != null && !s.arrived && s.onRoute && !s.offRoute && !ui.gpsLost) {
            if (overview) {
                val ahead = ui.steps.drop(s.stepIndex + 1).take(2)
                if (ahead.isNotEmpty()) Column(
                    Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).padding(10.dp),
                    verticalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    Text("Road ahead", color = c.textMuted, fontSize = 13.sp, fontWeight = FontWeight.Bold)
                    for (next in ahead) {
                        val distance = distanceText((next.atM - s.alongM).coerceAtLeast(0.0))
                        Text("$distance  ·  ${next.text}", color = c.text, fontSize = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    }
                }
            } else if (!(s.showLanes(ui.gpsLost) && step.laneArrows.isNotEmpty()) && step.branches.size in 2..5 && s.toStepM > 0 && s.toStepM <= minOf(500.0, s.laneRangeM) &&
                step.type in listOf(Navigation.Maneuver.ExitLeft, Navigation.Maneuver.ExitRight,
                    Navigation.Maneuver.KeepLeft, Navigation.Maneuver.KeepRight, Navigation.Maneuver.Continue)) {
                JunctionInset(step)
            }
        }
        when {
            ui.gpsOff -> StatusLine("Location is off: turn it on to keep your place", c.trafficSlow)
            ui.gpsDenied -> StatusLine("Location permission is off: allow it in Settings", c.trafficSlow)
            ui.gpsLost -> StatusLine("No GPS signal: estimating your position", c.trafficSlow)
        }
        if (s?.arrived == true && onParking != null) {
            Button(
                onClick = onParking, modifier = Modifier.heightIn(min = 52.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand),
            ) { Text("Parking near here", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
        }

        Spacer(Modifier.weight(1f))
        if (s != null && s.sectionActive && !ui.gpsLost && !s.arrived) {
            val reading = if (s.sectionMph > 0) "Average ${s.sectionMph.roundToInt()} mph" else "Measuring average…"
            Text(reading, Modifier.background(c.surface, RoundedCornerShape(12.dp)).padding(8.dp),
                color = c.text, fontSize = 15.sp, fontWeight = FontWeight.Bold)
        }
        if (s != null && s.signalsAhead > 0 && !ui.gpsLost && !s.arrived) {
            // A8: a traffic light drawn at the junction, with the distance beside it.
            val lights = Engine.displayDistance(s.nextSignalM)
            Row(Modifier.background(c.surface, RoundedCornerShape(12.dp)).padding(8.dp),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Column(
                    Modifier.background(Color(0xFF111111), RoundedCornerShape(4.dp)).padding(horizontal = 4.dp, vertical = 3.dp),
                    verticalArrangement = Arrangement.spacedBy(2.dp),
                ) {
                    for (dot in listOf(Color(0xFFEF4444), Color(0xFFFFB020), Color(0xFF22C55E))) {
                        Box(Modifier.size(7.dp).background(dot, CircleShape))
                    }
                }
                Text("Lights in ${lights.value} ${lights.unit}", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.Bold)
            }
        }
        if (s != null && s.camerasAhead > 0 && !ui.gpsLost && !s.arrived) {
            // A9 and A20: amber camera warning, in feet when close (Waze style), above the bottom bar.
            val feet = s.nextCameraM * 3.28084
            val camText = if (feet < 1000) "${(feet / 10).roundToInt() * 10} ft" else {
                val cam = Engine.displayDistance(s.nextCameraM)
                "${cam.value} ${cam.unit}"
            }
            Text("Speed camera in $camText" + if (s.camerasAhead > 1) " (${s.camerasAhead} ahead)" else "",
                Modifier.background(c.trafficSlow, RoundedCornerShape(12.dp)).padding(8.dp),
                color = Color(0xFF111111), fontSize = 15.sp, fontWeight = FontWeight.Bold)
        }
        if (s != null && s.humpsAhead > 0 && !ui.gpsLost && !s.arrived) {
            // A25: a speed hump or bump ahead, in feet when close, same style as the camera warning.
            val feet = s.nextHumpM * 3.28084
            val humpText = if (feet < 1000) "${(feet / 10).roundToInt() * 10} ft" else {
                val hump = Engine.displayDistance(s.nextHumpM)
                "${hump.value} ${hump.unit}"
            }
            Text("Speed bump in $humpText" + if (s.humpsAhead > 1) " (${s.humpsAhead} ahead)" else "",
                Modifier.background(c.surface, RoundedCornerShape(12.dp)).padding(8.dp),
                color = c.text, fontSize = 15.sp, fontWeight = FontWeight.Bold)
        }
        if (s != null && s.lowerLimitMph > 0 && !ui.gpsLost && !s.arrived) {
            val ahead = Engine.displayDistance(s.lowerLimitInM)
            Text("${s.lowerLimitMph} mph in ${ahead.value} ${ahead.unit}",
                Modifier.background(c.surface, RoundedCornerShape(12.dp)).padding(8.dp),
                color = c.text, fontSize = 15.sp, fontWeight = FontWeight.Bold)
        }
        // ---- speed and limit
        // A7: speed dial with the limit badge on its edge (Waze style).
        val limit = if (ui.gpsLost) 0 else s?.speedLimitMph ?: 0
        Box(Modifier.reportBox("speed", report).size(96.dp)) {
            Box(
                Modifier.fillMaxSize()
                    .background(if (ui.overLimit) RoadSign.limitRing else c.surface, CircleShape)
                    .border(3.dp, c.surfaceLine, CircleShape),
                contentAlignment = Alignment.Center,
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Text("${ui.speedMph}", color = if (ui.overLimit) Color.White else c.text, fontSize = 30.sp, fontWeight = FontWeight.Bold)
                    Text("mph", color = if (ui.overLimit) Color.White else c.textMuted, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                }
            }
            // C6: the sign sits on the top-right edge of the dial, clear of the speed digits.
            if (limit > 0) LimitSign(limit, 36, Modifier.align(Alignment.TopEnd).offset(x = 6.dp, y = (-6).dp))
        }
        // ---- arrival bar
        // Slim bar: minutes, arrival time, distance (Waze order), larger text. Search at the left (A18).
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Box(
            Modifier.size(52.dp).background(c.surface, CircleShape).clickable(onClick = onSearch),
            contentAlignment = Alignment.Center,
        ) { Text("Stop", color = c.text, fontSize = 12.sp, fontWeight = FontWeight.SemiBold) }
        Column(
            Modifier.weight(1f).reportBox("arrival", report).clickable(onClick = onBadge)
                .background(c.surface, RoundedCornerShape(16.dp)).padding(horizontal = 14.dp, vertical = 8.dp),
        ) {
            // With live traffic (online), the delay ahead is added.
            val secs = if (s?.arrived == true) 0.0 else (s?.remainingS ?: 0.0) + (ui.trafficDelayS ?: 0.0)
            val mins = (secs / 60).roundToInt().coerceAtLeast(if (secs > 0) 1 else 0)
            val d = Engine.displayDistance(s?.remainingM ?: 0.0)
            Row(verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(if (mins < 60) "$mins min" else "${mins / 60} h ${"%02d".format(mins % 60)}",
                    color = c.text, fontSize = 24.sp, fontWeight = FontWeight.Bold)
                Text(arrivalText(secs), color = c.text, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
                Text("${d.value} ${d.unit}", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.SemiBold)
            }
            // No traffic key: say so, rather than a made-up delay (rule B4).
            val delay = ui.trafficDelayS
            if (delay == null) {
                Text("Traffic unavailable", color = c.textMuted, fontSize = 12.sp)
            } else if (delay >= 60) {
                Text("Traffic +${(delay / 60).roundToInt()} min", color = if (delay >= 300) c.trafficSlow else c.textMuted, fontSize = 12.sp)
            }
        }
        }
    }
}

/** Tapping the arrival bar: add a stop (A18), or end the drive with a confirm step. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun TripSheet(
    destinationName: String, onEnd: () -> Unit, onDismiss: () -> Unit,
    startSearching: Boolean, searchStops: (String) -> List<Search.Result>, onAddStop: (Search.Result) -> String?,
) {
    val c = LocalDmColors.current
    var confirming by remember { mutableStateOf(false) }
    var searching by remember { mutableStateOf(startSearching) }
    var query by remember { mutableStateOf("") }
    var results by remember { mutableStateOf<List<Search.Result>>(emptyList()) }
    var problem by remember { mutableStateOf<String?>(null) }
    // Offline search, off the main thread, a short pause after typing.
    LaunchedEffect(query, searching) {
        if (searching) {
            delay(250)
            results = withContext(Dispatchers.IO) { searchStops(query) }
        }
    }
    ModalBottomSheet(onDismissRequest = onDismiss, containerColor = c.surface) {
        Column(Modifier.fillMaxWidth().padding(horizontal = 16.dp).padding(bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text("Trip to $destinationName", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            if (searching) {
                // A18: add a stop. Search while driving is for the passenger; the stop is added when chosen.
                OutlinedTextField(
                    value = query, onValueChange = { query = it }, singleLine = true,
                    label = { Text("Add a stop") }, modifier = Modifier.fillMaxWidth(),
                )
                results.forEach { r ->
                    Button(
                        onClick = {
                            val error = onAddStop(r)
                            if (error == null) onDismiss() else problem = error
                        },
                        modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text("${r.name}${if (r.area.isBlank()) "" else ", ${r.area}"}", fontSize = 15.sp) }
                }
                if (query.isNotBlank() && results.isEmpty()) Text("No match", color = c.textMuted, fontSize = 14.sp)
                problem?.let { Text(it, color = c.trafficSlow, fontSize = 14.sp) }
                Button(
                    onClick = { searching = false }, modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Back", fontSize = 15.sp) }
            } else if (!confirming) {
                Button(
                    onClick = { searching = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Add a stop", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                Button(
                    onClick = { confirming = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.danger, contentColor = Color.White),
                ) { Text("End drive", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            } else {
                Text("End this drive now?", color = c.text, fontSize = 16.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Button(onClick = onDismiss, modifier = Modifier.weight(1f).heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text)) { Text("Keep driving") }
                    Button(onClick = onEnd, modifier = Modifier.weight(1f).heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.danger, contentColor = Color.White)) { Text("End drive") }
                }
            }
        }
    }
}

/** Enlarge the actual exit bearings, separating close arms without changing their order. */
@Composable
private fun JunctionInset(step: Navigation.Step) {
    val c = LocalDmColors.current
    val sorted = step.branches.sorted()
    if (sorted.zipWithNext().any { (a, b) -> b - a < 1.0 }) return
    val spacing = minOf(35.0, 110.0 / (sorted.size - 1))
    val mid = (sorted.size - 1) / 2.0
    val offset = (sorted.average() * 0.5).coerceIn(-12.0, 12.0)
    Column(Modifier.background(c.surface, RoundedCornerShape(16.dp)).padding(8.dp),
        horizontalAlignment = Alignment.CenterHorizontally) {
        Canvas(Modifier.size(116.dp, 86.dp)) {
            val fork = Offset(size.width / 2, size.height * 0.62f)
            val base = Offset(fork.x, size.height * 0.95f)
            val route = c.route
            for (arm in step.branches.asReversed()) {
                val chosen = arm == step.branches.first()
                val angle = Math.toRadians(offset + (sorted.indexOf(arm) - mid) * spacing)
                val v = Offset(kotlin.math.sin(angle).toFloat(), -kotlin.math.cos(angle).toFloat())
                val tip = fork + v * (size.height * 0.51f)
                val ink = if (chosen) route else c.textMuted.copy(alpha = 0.48f)
                drawLine(ink, fork, tip, 7.dp.toPx(), StrokeCap.Round)
                if (chosen) {
                    drawLine(ink, base, fork, 7.dp.toPx(), StrokeCap.Round)
                    val wing = Offset(-v.y, v.x) * 8.dp.toPx()
                    val back = tip - v * 10.dp.toPx()
                    drawLine(ink, tip, back + wing, 5.dp.toPx(), StrokeCap.Round)
                    drawLine(ink, tip, back - wing, 5.dp.toPx(), StrokeCap.Round)
                }
            }
        }
        if (step.junction.isNotEmpty()) Text("J${step.junction}", color = c.text, fontWeight = FontWeight.Bold)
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

/**
 * C2 (plan section 14): the last 0.1 mile before a turn is shown in feet, as Waze does;
 * otherwise yards and miles. This overrides the units rule for turns: Peter's call, recorded in the plan.
 */
internal fun turnDistanceText(metres: Double): String {
    if (metres in 0.0..160.9) return "${(metres * 3.28084 / 10).roundToInt() * 10} ft"
    val d = Engine.displayDistance(metres)
    return "${d.value} ${d.unit}"
}
