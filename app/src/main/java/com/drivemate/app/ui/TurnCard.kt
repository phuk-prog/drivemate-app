package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.ui.graphics.Shape
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Navigation
import kotlin.math.roundToInt
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.RoadSign

/**
 * What to do next, in one panel: the turn, and in a strip along the bottom edge the turn after it and the lanes. DriveMate sapphire to the top of the glass, with the distance as the biggest thing on the screen.
 */
@Composable
internal fun GuidancePanel(
    ui: DriveController.Ui, s: Navigation.State?, step: Navigation.Step?, then: Navigation.Step?,
    destinationName: String, stage: DriveStage, modifier: Modifier, shape: Shape, /** The clock and the camera hole: the card is behind them, its words are not. */ room: PaddingValues,
) {
    val look = DriveLook.of(LocalDmColors.current.map)
    Column(modifier.fillMaxWidth().clip(shape).background(look.brush).padding(room)) {
        if (s == null || step == null || s.arrived || s.offRoute || s.turnRound) {
            Column(Modifier.padding(horizontal = 18.dp, vertical = 16.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                val title = when {
                    s?.arrived == true -> "You have arrived"
                    s?.offRoute == true -> if (LocalDriveShow.current.manual) "Off your route" else "Finding a new route…"
                    s?.turnRound == true -> "Turn round where it is safe"
                    else -> "Finding your position…"
                }
                Text(title, color = look.ink, fontSize = 26.sp, fontWeight = FontWeight.Bold)
                if (s?.arrived == true) {
                    Text(destinationName, color = look.ink, fontSize = 18.sp)
                    val actual = ui.actualS
                    if (actual != null && ui.plannedS > 0.0) Text(
                        "Planned ${durationText(ui.plannedS)} · Took ${durationText(actual)}" + (if (ui.routeChanged) " · Rerouted" else ""),
                        color = look.ink, fontSize = 15.sp,
                    )
                }
            }
            return@Column
        }
        // A2: the lanes for this turn; before that, those for a junction to go straight through on the way to it. Only where the map knows them.
        val pass = if (ui.unsure || !s.onRoute) null else ui.passes.getOrNull(s.passIndex)
        val painted = pass?.lanesAt(s.laneStage) ?: if (s.showLanes(ui.unsure)) step.lanesAt(s.laneStage) else null
        val to = if (pass != null) s.toPassM else s.toStepM
        if (pass != null) {
            PassRow(pass, s, step)
            if (pass.ring > 0) RingLanes(ui, s, step)
        } else {
            TurnRow(ui, s, step, destinationName, stage)
            val gantry = !ui.gpsLost && hasGantry(s, step)
            // Only on a tall screen, and kept until the turn is made: a picture that changes on the way in is no help.
            val tall = androidx.compose.ui.platform.LocalConfiguration.current.run { screenHeightDp >= 720 && screenWidthDp < screenHeightDp }
            // From about 18 seconds away; once up it stays, also when the car slows down.
            val seen = remember(s.stepIndex) { booleanArrayOf(false) }
            if (s.toStepM <= (ui.speedMph * 0.447 * 18).coerceIn(150.0, 500.0)) seen[0] = true
            val picture = if (tall && !ui.gpsLost && !ui.unsure && s.onRoute && seen[0] && s.toStepM in 0.0..500.0) junctionLook(step) else null
            RingLanes(ui, s, step)
            if (gantry || picture != null) Column(Modifier.padding(start = 12.dp, end = 12.dp, bottom = 10.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                if (gantry) Gantry(s, step)
                if (picture != null) JunctionLookBox(picture, step)
            }
        }
        if (!ui.gpsLost && s.onRoute && to < countdownFromM(ui.speedMph * 0.447)) CountdownBar(if (pass != null) -1 - s.passIndex else s.stepIndex, to, countdownFromM(ui.speedMph * 0.447))
        // C1, C4: the turn after this one, and not the arrival. Past a junction to go straight through, the turn itself is the one after.
        val after = (if (pass != null) step.takeIf { pass.ring == 0 } else then)?.takeIf { it.type != Navigation.Maneuver.Arrive }
        LowerStrip(after, if (pass != null) s.toStepM - s.toPassM else s.thenGapM, painted, (1 - to / maxOf(s.laneRangeM, 1.0)).toFloat())
    }
}

/** The roundabout with its lanes and the one to follow all the way: only where the paint is known at every way out, and only on a tall screen, near it. */
@Composable
internal fun RingLanes(ui: DriveController.Ui, s: Navigation.State, step: Navigation.Step) {
    val plan = step.ringPlan ?: return
    val tall = androidx.compose.ui.platform.LocalConfiguration.current.run { screenHeightDp >= 720 && screenWidthDp < screenHeightDp }
    val seen = remember(s.stepIndex) { booleanArrayOf(false) }
    if (s.toStepM <= (ui.speedMph * 0.447 * 18).coerceIn(200.0, 500.0)) seen[0] = true
    if (!tall || !seen[0] || ui.gpsLost || ui.unsure || !s.onRoute || step.ringExitDeg < 0) return
    val look = DriveLook.of(LocalDmColors.current.map)
    Row(Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, bottom = 10.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
        val says = "Lane ${plan.inLane} from the left leads to your exit"
        Canvas(Modifier.size(128.dp).semantics { contentDescription = says }) {
            drawIntoCanvas { TurnArt.ringLanes(it.nativeCanvas, size.width, Color(0xFF52658F).toArgb(), Color(0xB3FFFFFF).toArgb(), look.glow.toArgb(), step.ringExitDeg, step.ringArmsDeg, plan.inLane, plan.outLane, plan.entry, plan.most) }
        }
        Column(Modifier.weight(1f)) {
            Text(if (plan.inLane == 1) "Left lane" else if (plan.inLane == plan.entry) "Right lane" else "Lane ${plan.inLane} from the left", color = look.ink, fontSize = 22.sp, lineHeight = 26.sp, fontWeight = FontWeight.Bold)
            Text("Stay in it all the way to your exit", color = look.quiet, fontSize = 17.sp, lineHeight = 21.sp, fontWeight = FontWeight.SemiBold)
        }
    }
}

/** A turn further on, looked at from the turn card: [n] turns after the next one, [inM] metres from the car. */
@Composable
internal fun PeekPanel(step: Navigation.Step, inM: Double, n: Int, modifier: Modifier, shape: Shape, room: PaddingValues) {
    val look = DriveLook.of(LocalDmColors.current.map)
    Column(modifier.fillMaxWidth().clip(shape).background(look.strip).padding(room).padding(horizontal = 16.dp, vertical = 12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Text(if (n == 1) "Looking ahead: the turn after the next" else "Looking ahead: $n turns after the next", color = look.quiet, fontSize = 15.sp, fontWeight = FontWeight.Bold)
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            ManeuverIcon(step.type, step.turnDeg, look.ink, 56.dp, step.text, step.ringArmsDeg, step.ringExitDeg)
            Column(Modifier.weight(1f)) {
                Text(turnDistanceText(maxOf(inM, 0.0)), color = look.ink, fontSize = 30.sp, lineHeight = 34.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                Text(step.text, color = look.ink, fontSize = 18.sp, lineHeight = 22.sp, fontWeight = FontWeight.SemiBold, maxLines = 3, overflow = TextOverflow.Ellipsis)
            }
        }
    }
}

/**
 * How much of the approach is left, as a line that runs out at the turn. It starts at [start] metres and only ever gets
 * shorter for one turn: a small slip back of the position is not worth a flicker.
 */
@Composable
internal fun CountdownBar(key: Int, toM: Double, start: Double) {
    val look = DriveLook.of(LocalDmColors.current.map)
    // The start is kept from when it first showed; the length left is the shortest so far.
    val from = remember(key) { maxOf(start, toM) }
    val least = remember(key) { doubleArrayOf(toM) }
    least[0] = if (toM > least[0] + 40) toM else minOf(least[0], toM)
    val left = (least[0] / from).coerceIn(0.0, 1.0).toFloat()
    Box(Modifier.fillMaxWidth().height(6.dp).background(Color(0x40000000))) {
        Box(Modifier.fillMaxWidth(left).fillMaxHeight().background(look.glow))
    }
}

/** At the turn itself a number of yards is no use any more. */
internal const val NOW_M = 14.0

/** The distance to a turn, which only gets shorter: a position that slips back a little does not make the number jump about. */
@Composable
internal fun countdownText(key: Int, toM: Double, arrive: Boolean): String {
    val least = remember(key) { doubleArrayOf(toM) }
    least[0] = if (toM > least[0] + 40) toM else minOf(least[0], toM)
    return if (least[0] <= NOW_M && !arrive) "Now" else turnDistanceText(least[0])
}

/** From how far out the bar shows: some 20 seconds, and never less than lane range in town. */
internal fun countdownFromM(speedMps: Double): Double = (speedMps * 20).coerceIn(200.0, 800.0)

/** A sign's words without the road number that stands beside them already: "A560 Cheadle" next to an A560 is "Cheadle", and "M56" next to an M56 nothing. */
internal fun besideNumber(words: String, ref: String): String {
    if (ref.isBlank()) return words
    if (words == ref) return ""
    return if (words.startsWith(ref) && words.getOrNull(ref.length)?.let { it == ' ' || it == ',' } == true) words.drop(ref.length).trimStart(' ', ',') else words
}

/** The turn after this one in a word or two, to go after "Then". */
internal fun thenWords(step: Navigation.Step): String = when (step.type) {
    Navigation.Maneuver.KeepLeft -> "keep left"
    Navigation.Maneuver.KeepRight -> "keep right"
    Navigation.Maneuver.SlightLeft -> "bear left"
    Navigation.Maneuver.SlightRight -> "bear right"
    Navigation.Maneuver.Left -> "left"
    Navigation.Maneuver.Right -> "right"
    Navigation.Maneuver.SharpLeft -> "sharp left"
    Navigation.Maneuver.SharpRight -> "sharp right"
    Navigation.Maneuver.UTurn -> "U-turn"
    Navigation.Maneuver.ExitLeft, Navigation.Maneuver.ExitRight -> if (step.junction.isBlank()) "exit" else "exit J${step.junction}"
    Navigation.Maneuver.Roundabout, Navigation.Maneuver.MiniRoundabout -> when (step.roundaboutExit) {
        0 -> "roundabout"
        1 -> "1st exit"
        2 -> "2nd exit"
        3 -> "3rd exit"
        else -> "${step.roundaboutExit}th exit"
    }
    else -> "ahead"
}

/**
 * The strip along the turn card's lower edge: what comes after this turn on the left, the lanes on the right. Lanes alone have it all
 * and are bigger; where both do not fit beside each other the lanes go under it. Nothing to say: no strip.
 */
@Composable
internal fun LowerStrip(then: Navigation.Step?, gapM: Double, lanes: Navigation.Lanes?, /** 0 far off, 1 at the junction. */ near: Float) {
    if (then == null && lanes == null) return
    val look = DriveLook.of(LocalDmColors.current.map)
    BoxWithConstraints(Modifier.fillMaxWidth().background(look.strip).padding(horizontal = 14.dp, vertical = 7.dp)) {
        val words = then?.let { thenWords(it) }.orEmpty()
        val bold = TextStyle(fontSize = 17.sp, fontWeight = FontWeight.Bold)
        val left = if (then == null) 0.dp else with(LocalDensity.current) {
            38.dp + rememberTextMeasurer().measure("Then $words", LocalTextStyle.current.merge(bold), maxLines = 1, softWrap = false).size.width.toDp() + 4.dp
        }
        val n = lanes?.arrows?.size ?: 0
        // Under 28 dp a lane's arrow can no longer be read at a glance.
        val beside = then == null || lanes == null || (maxWidth - left - 22.dp - 6.dp * (n - 1)) / n >= 28.dp
        val next: @Composable () -> Unit = {
            if (then != null) Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                ManeuverIcon(then.type, then.turnDeg, look.ink, 30.dp, then.text, then.ringArmsDeg, then.ringExitDeg)
                Column {
                    Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) {
                        Text("Then", color = look.quiet, fontSize = 17.sp, lineHeight = 20.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
                        Text(words, color = look.ink, fontSize = 17.sp, lineHeight = 20.sp, fontWeight = FontWeight.Bold, maxLines = 1)
                    }
                    Text(turnDistanceText(gapM), color = look.quiet, fontSize = 14.sp, lineHeight = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
                }
            }
        }
        when {
            lanes == null -> next()
            then == null -> Column(horizontalAlignment = Alignment.CenterHorizontally) { LaneStrip(lanes, Modifier.fillMaxWidth(), near, 56.dp); if (lanes.usual) UsualLane() }
            beside -> Row(Modifier.fillMaxWidth().height(androidx.compose.foundation.layout.IntrinsicSize.Min), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.width(left)) { next() }
                Spacer(Modifier.weight(1f))
                Box(Modifier.width(1.dp).fillMaxHeight().background(look.quiet.copy(alpha = 0.35f)))
                Spacer(Modifier.width(10.dp))
                val each = minOf((this@BoxWithConstraints.maxWidth - left - 22.dp - 6.dp * (n - 1)) / n, 44.dp)
                Column(horizontalAlignment = Alignment.CenterHorizontally) { LanesInARow(lanes, near, each, 6.dp); if (lanes.usual) UsualLane() }
            }
            else -> Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                next()
                LaneStrip(lanes, Modifier.fillMaxWidth(), near, 48.dp)
                if (lanes.usual) UsualLane()
            }
        }
    }
}

/** Under lanes that go by the rule of the road and not by what is painted, which the map does not know: the signs come first. */
@Composable
internal fun UsualLane() = Text("Usual lane · check signs", color = DriveLook.of(LocalDmColors.current.map).quiet, fontSize = 13.sp, lineHeight = 16.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)

/** Straight through a junction where some lanes leave the road: how far, and what to stay on. The strip under it has the lanes and the next turn. */
@Composable
internal fun PassRow(pass: Navigation.Pass, s: Navigation.State, step: Navigation.Step) {
    val look = DriveLook.of(LocalDmColors.current.map)
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        if (pass.ring > 0 && step.roundaboutExit > 0) RoundaboutIcon(step, look.ink, 82.dp)
        else ManeuverIcon(Navigation.Maneuver.Continue, 0.0, look.ink, 68.dp, "Ahead")
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            OneLine(turnDistanceText(s.toPassM), look.ink, 42, 46, FontWeight.Bold)
            Text(pass.label(s.roadRefStyle == Navigation.RefStyle.Motorway), color = look.quiet, fontSize = 21.sp, lineHeight = 25.sp, fontWeight = FontWeight.Bold,
                maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
    }
}

/** Whether a big road sign is due: a slip road or a split of a fast road, near enough, with the places signed there known. */
internal fun hasGantry(s: Navigation.State, step: Navigation.Step): Boolean =
    step.towards.isNotBlank() && s.toStepM <= 800 && s.roadRefStyle != Navigation.RefStyle.Other && s.roadRefStyle != Navigation.RefStyle.None &&
        (step.type == Navigation.Maneuver.ExitLeft || step.type == Navigation.Maneuver.ExitRight ||
            step.type == Navigation.Maneuver.KeepLeft || step.type == Navigation.Maneuver.KeepRight)

/**
 * The sign over the road as the driver will see it: blue on a motorway, green on an A road, with the junction's number, the road and
 * the places it leads to. Only what the map says is signed there; nothing is made up.
 */
@Composable
internal fun Gantry(s: Navigation.State, step: Navigation.Step) {
    val shape = RoundedCornerShape(10.dp)
    Column(
        Modifier.fillMaxWidth().clip(shape).background(if (s.roadRefStyle == Navigation.RefStyle.Motorway) RoadSign.motorway else RoadSign.primaryGreen)
            .border(2.dp, Color.White, shape).padding(horizontal = 10.dp, vertical = 8.dp).semantics { contentDescription = "Road sign" },
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally), itemVerticalAlignment = Alignment.CenterVertically) {
            if (step.junction.isNotBlank()) Box(Modifier.background(Color(0xFF111111), RoundedCornerShape(4.dp)).padding(horizontal = 6.dp, vertical = 1.dp)) {
                Text(step.junction, color = Color.White, fontSize = 17.sp, fontWeight = FontWeight.Bold)
            }
            RoadChip(step.ref, step.refStyle, 18)
            val places = besideNumber(step.towards, step.ref)
            if (places.isNotEmpty()) Text(places, color = Color.White, fontSize = 21.sp, lineHeight = 25.sp, fontWeight = FontWeight.Bold, maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
internal fun TurnRow(ui: DriveController.Ui, s: Navigation.State, step: Navigation.Step, destinationName: String, stage: DriveStage) {
    val look = DriveLook.of(LocalDmColors.current.map)
    // Distance along the route to this decision, never to the following one.
    val type = step.type
    val motorway = s.roadRefStyle == Navigation.RefStyle.Motorway
    val exit = type == Navigation.Maneuver.ExitLeft || type == Navigation.Maneuver.ExitRight
    val keep = type == Navigation.Maneuver.KeepLeft || type == Navigation.Maneuver.KeepRight
    val ring = type == Navigation.Maneuver.Roundabout
    val arrive = type == Navigation.Maneuver.Arrive
    val cruise = motorway && s.toStepM > s.laneRangeM && s.roadRef.isNotBlank() && (exit || keep || type == Navigation.Maneuver.Continue)
    val road = step.road.takeUnless { it == step.ref || it == "Junction ${step.junction}" }.orEmpty()
    val junction = if (step.junction.isBlank()) "" else " at J${step.junction}"
    val action = when {
        cruise -> "Continue on ${s.roadRef}" + (if (step.junction.isBlank()) "" else " to J${step.junction}")
        arrive -> when {
            step.text.endsWith("on the left") -> "Arrive, on your left"
            step.text.endsWith("on the right") -> "Arrive, on your right"
            else -> "Arrive"
        }
        exit -> (if (s.roadRef.isBlank()) "Take exit" else "Leave ${s.roadRef}") + junction + (if (type == Navigation.Maneuver.ExitRight) " on the right" else "")
        keep -> (if (type == Navigation.Maneuver.KeepLeft) "Keep left" else "Keep right") + junction
        // The number is in the ring. Right round and back is told in words: its way in and its way out are drawn on top of each other.
        ring && step.roundaboutExit > 0 -> if (kotlin.math.abs(step.ringExitDeg - 180.0) < 20.0) "Go all the way round" else ""
        type == Navigation.Maneuver.MiniRoundabout -> "Mini-roundabout, " + when {
            kotlin.math.abs(step.turnDeg) <= 35 -> "ahead"
            kotlin.math.abs(step.turnDeg) >= 150 -> "back"
            step.turnDeg < 0 -> "left"
            else -> "right"
        }
        type == Navigation.Maneuver.UTurn -> "Make a U-turn"
        type == Navigation.Maneuver.Join -> "Join motorway"
        type == Navigation.Maneuver.SharpLeft -> "Sharp left"
        type == Navigation.Maneuver.SharpRight -> "Sharp right"
        s.turnNumber > 0 && !ui.unsure && (type == Navigation.Maneuver.Left || type == Navigation.Maneuver.Right) ->
            (if (s.turnNumber == 2) "2nd " else "3rd ") + (if (type == Navigation.Maneuver.Left) "left" else "right")
        ring -> when {
            step.text.startsWith("Enter") -> "Enter roundabout"
            step.text.startsWith("Leave") -> "Leave roundabout"
            kotlin.math.abs(step.turnDeg) >= 150 -> "Go all the way round"
            step.turnDeg > 35 -> "Exit right"
            step.turnDeg < -35 -> "Exit left"
            else -> "Ahead at roundabout"
        }
        type == Navigation.Maneuver.Continue -> "Continue ahead"
        else -> ""
    }
    Row(
        Modifier.fillMaxWidth().padding(horizontal = 16.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        val fork = !cruise && !ui.gpsLost && step.branches.size in 2..5 && s.toStepM > 0 &&
            s.toStepM <= minOf(500.0, s.laneRangeM) && keep && separateArms(step)
        when {
            fork -> JunctionFork(step, look.ink)
            ring && step.roundaboutExit > 0 -> RoundaboutIcon(step, look.ink, stage.icon + 14.dp)
            else -> ManeuverIcon(if (cruise) Navigation.Maneuver.Continue else type, if (cruise) 0.0 else step.turnDeg,
                look.ink, stage.icon, step.text, step.ringArmsDeg, step.ringExitDeg, before = if (cruise || ui.unsure) 0 else maxOf(0, s.turnNumber - 1))
        }
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            OneLine(if (ui.speedMph < 2 && s.alongM < 15 && s.toStepM <= NOW_M && !arrive) "When you set off" else countdownText(s.stepIndex, s.toStepM, arrive), look.ink, stage.figures.value.toInt(), stage.line.value.toInt(), FontWeight.Bold)
            if (action.isNotBlank()) Text(action, color = look.ink, fontSize = 20.sp, fontWeight = FontWeight.Bold, maxLines = 2, overflow = TextOverflow.Ellipsis)
            if (!cruise && (ui.gpsLost || !hasGantry(s, step))) {
                val label = when {
                    arrive -> destinationName
                    exit || keep -> besideNumber(road, step.ref)
                    else -> besideNumber(road.ifBlank { step.towards }, step.ref)
                }
                val detail = if (step.ref.isBlank() && label.isBlank() && action.isBlank()) step.text else label
                if (step.ref.isNotBlank() || detail.isNotBlank()) FlowRow(
                    horizontalArrangement = Arrangement.spacedBy(8.dp), itemVerticalAlignment = Alignment.CenterVertically,
                ) {
                    RoadChip(step.ref, step.refStyle, 17)
                    if (detail.isNotBlank()) Text(detail, color = look.quiet, fontSize = 21.sp, lineHeight = 25.sp,
                        fontWeight = FontWeight.Bold, maxLines = 3, overflow = TextOverflow.Ellipsis)
                }
            }
            (quietWords(ui, s) ?: missWords(ui, s, step, stage))?.let { Text(it, color = look.quiet, fontSize = 16.sp, lineHeight = 20.sp, fontWeight = FontWeight.SemiBold, maxLines = 1) }
        }
    }
}

/** On a long stretch: how long there is nothing to do, in time, which is easier to use than miles. Null when that is short, or not to be relied on. */
internal fun quietWords(ui: DriveController.Ui, s: Navigation.State): String? {
    if (ui.unsure || !s.onRoute || s.offRoute || s.quietS < QUIET_S || s.passIndex >= 0 || s.trouble.isNotEmpty()) return null
    return "Nothing to do for ${durationText(s.quietS)}"
}

/** Five minutes: under that the distance says enough. */
private const val QUIET_S = 300.0

/** What it costs to go past the turn: a hard one is easier to take when missing it is no matter. Not far off, and not at the turn itself. */
internal fun missWords(ui: DriveController.Ui, s: Navigation.State, step: Navigation.Step, stage: DriveStage): String? {
    if (ui.unsure || !s.onRoute || s.offRoute || stage != DriveStage.Near || s.toStepM > maxOf(500.0, ui.speedMph * 0.447 * 45)) return null
    if (step.type == Navigation.Maneuver.Roundabout && step.roundaboutExit > 0) return if (ui.missShown) "Miss it: go round again" else null
    val costs = ui.missS?.takeIf { ui.missStep == s.stepIndex } ?: return null
    return if (costs < 40) "Miss it: no time lost" else "Miss it: +${maxOf(1, (costs / 60).roundToInt())} min"
}

/** Overview: the next two decisions after this one. */
@Composable
internal fun RoadAhead(ui: DriveController.Ui, s: Navigation.State) {
    val c = LocalDmColors.current
    val ahead = ui.steps.drop(s.stepIndex + 1).take(2)
    if (ahead.isEmpty()) return
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        Text("Road ahead", color = c.textMuted, fontSize = 13.sp, fontWeight = FontWeight.Bold)
        for (next in ahead) Text(
            "${turnDistanceText((next.atM - s.alongM).coerceAtLeast(0.0))}  ·  ${next.text}",
            color = c.text, fontSize = 15.sp, maxLines = 2, overflow = TextOverflow.Ellipsis,
        )
    }
}

/** False when two arms leave in the same direction: a drawing could not tell them apart. */
internal fun separateArms(step: Navigation.Step) = step.branches.sorted().zipWithNext().none { (a, b) -> b - a < 1.0 }

/**
 * Where to draw the arms of a fork: the way to take at its own angle, as on the road, and the others beside it on their
 * own side, never so close that they cannot be told apart. (Spreading them evenly made a straight road look like a bend.)
 */
internal fun forkAngles(step: Navigation.Step): List<Pair<Double, Boolean>> {
    val mine = step.branches.first()
    val at = step.arrowDeg
    val out = mutableListOf(at to true)
    val least = if (step.branches.size > 2) 38.0 else 54.0 // with only two there is room to set them well apart
    for (side in listOf(-1, 1)) {
        var last = at
        for (arm in step.branches.drop(1).filter { (it - mine) * side > 0 }.sortedBy { (it - mine) * side }) {
            last = if (side > 0) maxOf(at + (arm - mine), last + least) else minOf(at + (arm - mine), last - least)
            out += last.coerceIn(-100.0, 100.0) to false
        }
    }
    return out
}

/** The real fork in place of a plain arrow: the way to take in white, the others faint. */
@Composable
internal fun JunctionFork(step: Navigation.Step, color: Color) {
    val arms = forkAngles(step)
    Canvas(Modifier.size(72.dp).semantics { contentDescription = step.text }) {
        drawIntoCanvas { c -> TurnArt.fork(c.nativeCanvas, size.width, color.toArgb(), arms.first().first, arms.drop(1).map { it.first }) }
    }
}
