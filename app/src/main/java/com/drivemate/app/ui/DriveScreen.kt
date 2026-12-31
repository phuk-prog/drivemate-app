package com.drivemate.app.ui

import androidx.compose.foundation.background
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
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.layout.union
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.setValue
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.Text
import com.drivemate.app.engine.Search
import kotlinx.coroutines.delay
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.remember
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Navigation
import com.drivemate.app.map.DriveMap
import com.drivemate.app.map.MapEngine
import com.drivemate.app.routing.DriveController
import com.drivemate.app.ui.theme.LocalDmColors
import kotlin.math.roundToInt

@Composable
fun DriveScreen(
    ui: DriveController.Ui, destinationName: String, nowMs: Long, map: MapEngine, onEnd: () -> Unit,
    voiceOn: Boolean, toggleVoice: () -> Unit, routePoints: () -> DoubleArray,
    onParking: (() -> Unit)? = null,
    searchStops: (String) -> List<Search.Result> = { emptyList() },
    onAddStop: (Search.Result) -> String? = { null },
    /** The stops still to be made, changed by the driver; and put in the quickest order. */
    onStops: (List<SavedPlace>) -> String? = { null }, onBestOrder: suspend () -> String = { "" },
    onFaster: (Boolean) -> Unit = {},
    /** What the driver can say about the road here. */
    report: Report = Report(),
    onHud: (() -> Unit)? = null,
    /** Voice commands: a tap to talk, and what the microphone is doing. Null: this phone cannot understand speech by itself. */
    mic: Mic? = null,
    /** The phone is to the driver's right: the buttons go to its left edge. */
    phoneOnRight: Boolean = false,
    music: (@Composable () -> Unit)? = null,
    /** "This road is blocked", for so many metres: what was done, in words. Null: not offered. */
    onBlock: (suspend (Double) -> String)? = null,
    /** The driver takes back the last block. Null: there is none. */
    onUnblock: (() -> Unit)? = null,
    dashcam: Dashcam? = null,
    trip: Trip = Trip(),
) {
    val look = LocalDmColors.current.map
    LightBarIcons()
    DisposableEffect(map) { onDispose { map.follow() } }
    DriveLayout(
        ui, destinationName, nowMs, onEnd, voiceOn, toggleVoice, onParking, searchStops, onAddStop,
        follow = { map.follow() }, moved = map.moved.collectAsState().value,
        showRoute = { map.showRoutes(listOf(routePoints()), 0.36f, 0.25f) }, onFaster = onFaster, music = music, onBlock = onBlock, onUnblock = onUnblock, onStops = onStops, onBestOrder = onBestOrder, report = report, onHud = onHud, phoneOnRight = phoneOnRight, mic = mic, dashcam = dashcam, trip = trip,
    ) { keep -> DriveMap(map, look = look, centerY = LocalDriveShow.current.carAt, modifier = Modifier.fillMaxSize(), keepClear = keep) }
}

/** The driving screen over any map ([map] gets the boxes the cards cover), so it can be drawn in tests without one. */
@Composable
internal fun DriveLayout(
    ui: DriveController.Ui, destinationName: String, nowMs: Long, onEnd: () -> Unit,
    voiceOn: Boolean, toggleVoice: () -> Unit, onParking: (() -> Unit)?,
    searchStops: (String) -> List<Search.Result>, onAddStop: (Search.Result) -> String?,
    follow: () -> Unit, showRoute: () -> Unit, onFaster: (Boolean) -> Unit = {}, /** What is playing, with its buttons; null: nothing, or not wanted. */ music: (@Composable () -> Unit)? = null,
    onBlock: (suspend (Double) -> String)? = null, onUnblock: (() -> Unit)? = null,
    onStops: (List<SavedPlace>) -> String? = { null }, onBestOrder: suspend () -> String = { "" },
    report: Report = Report(), onHud: (() -> Unit)? = null, phoneOnRight: Boolean = false, mic: Mic? = null, dashcam: Dashcam? = null, trip: Trip = Trip(),
    /** The map has been moved by hand and the car may be off the screen. */ moved: Boolean = false,
    map: @Composable (FloatArray) -> Unit,
) {
    val c = LocalDmColors.current
    val carAt = LocalDriveShow.current.carAt
    val s = ui.state
    val step = s?.stepIndex?.takeIf { it >= 0 && it < ui.steps.size }?.let { ui.steps[it] }
    val then = s?.thenIndex?.takeIf { it >= 0 && it < ui.steps.size }?.let { ui.steps[it] }
    // Cards report where they are, so map labels and road icons are not hidden under them.
    val boxes = remember { mutableStateMapOf<String, Rect>() }
    val keep = boxes.values.flatMap { listOf(it.left, it.top, it.right, it.bottom) }.toFloatArray()
    var overview by remember { mutableStateOf(false) }
    var tripSheet by remember { mutableStateOf(false) }
    var stopSearch by remember { mutableStateOf(false) }
    var ending by remember { mutableStateOf(false) }
    var reporting by remember { mutableStateOf(false) }
    // These words are big already. The phone's text size makes them up to a third bigger; beyond that the cards would cover the car.
    val density = LocalDensity.current
    val readable = remember(density) { Density(density.density, minOf(density.fontScale, 1.3f)) }
    BoxWithConstraints(Modifier.fillMaxSize().background(c.ground)) { val sideways = maxWidth > maxHeight; CompositionLocalProvider(LocalDensity provides readable) {
        map(keep)
        // Sideways the clock and battery are over the map as well: a shade behind them that fades out. Upright the turn card is behind them.
        if (sideways) Box(Modifier.fillMaxWidth().background(Brush.verticalGradient(listOf(Color(0xCC0B132B), Color(0x000B132B)))).statusBarsPadding().height(14.dp))
        // A19: the road the car is on, under the car.
        if (s != null && !s.arrived && !s.offRoute && s.roadName.isNotBlank()) {
            BoxWithConstraints(Modifier.fillMaxSize()) {
                // Only where there is room between the car and the cards at the bottom: beside the speed, never over it or a warning.
                val style = LocalTextStyle.current.copy(fontSize = 14.sp, lineHeight = 20.sp, fontWeight = FontWeight.Bold)
                val text = rememberTextMeasurer().measure(s.roadName, style, maxLines = 1, softWrap = false).size
                val at = with(LocalDensity.current) {
                    val w = minOf(text.width + 26.dp.toPx(), 220.dp.toPx())
                    val h = text.height + 8.dp.toPx()
                    val y = maxHeight.toPx() * (carAt + 0.032f)
                    val gap = 6.dp.toPx()
                    val dial = boxes["speed"]?.takeIf { it.top < y + h && it.bottom > y }
                    val x = maxOf((maxWidth.toPx() - w) / 2, (dial?.right ?: 0f) + gap)
                    val me = Rect(x, y, x + w, y + h)
                    me.takeIf { maxHeight >= 560.dp && me.right < maxWidth.toPx() - gap && listOf("warning", "arrival", "music", "tools", "compass").none { k -> boxes[k]?.overlaps(me) == true } }
                }
                if (at == null) DisposableEffect(Unit) { boxes.remove("road"); onDispose {} }
                else Box(
                    Modifier.offset { IntOffset(at.left.roundToInt(), at.top.roundToInt()) }.widthIn(max = 220.dp)
                        .reportBox("road") { k, r -> boxes[k] = r }
                        .background(c.surface, RoundedCornerShape(50)).border(1.5.dp, c.surfaceLine, RoundedCornerShape(50))
                        .padding(horizontal = 12.dp, vertical = 4.dp),
                ) { Text(s.roadName, color = c.text, style = style, maxLines = 1, overflow = TextOverflow.Ellipsis) }
            }
        }
        DriveCards(
            ui, s, step, then, destinationName, nowMs, onParking, overview, voiceOn, toggleVoice,
            toggleOverview = { if (moved && !overview) follow() else { overview = !overview; if (!overview) follow() } },
            follow = { overview = false; follow() },
            onTrip = { stopSearch = false; ending = false; tripSheet = true },
            onSearch = { stopSearch = true; ending = false; tripSheet = true },
            onWrong = report.wrong?.let { keep -> { keep(""); Unit } },
            onReport = { stopSearch = false; ending = false; reporting = true; tripSheet = true },
            onEnd = { stopSearch = false; ending = true; tripSheet = true }, onDone = onEnd, onFaster = onFaster, music = music, phoneOnRight = phoneOnRight, mic = mic, dashcam = dashcam, moved = moved,
        ) { key, r -> if (r == null) boxes.remove(key) else boxes[key] = r }
        if (tripSheet) CompositionLocalProvider(LocalDensity provides density) {
            TripSheet(destinationName, onEnd, { tripSheet = false; reporting = false }, stopSearch, ending, searchStops, onAddStop, onBlock.takeIf { s != null && !s.arrived && !s.offRoute }, onUnblock, ui.stops, onStops, onBestOrder, report, ui.speedMph >= 3, onHud, trip,
                if (s == null || s.arrived || s.offRoute || s.stepIndex < 0) emptyList() else ui.steps.drop(s.stepIndex), s?.alongM ?: 0.0, startReporting = reporting)
        }
        LaunchedEffect(overview, s?.stepIndex, s?.offRoute, s?.rerouted) {
            if (overview) {
                if (s?.offRoute != true && s?.rerouted != true) {
                    showRoute()
                    delay(8000)
                }
                overview = false
                follow()
            }
        }
    } }
}

internal fun Modifier.reportBox(key: String, report: (String, Rect) -> Unit) =
    onGloballyPositioned { report(key, it.boundsInRoot()) }

@Composable
internal fun DriveCards(
    ui: DriveController.Ui,
    s: Navigation.State?,
    step: Navigation.Step?,
    then: Navigation.Step?,
    destinationName: String,
    nowMs: Long,
    onParking: (() -> Unit)?,
    overview: Boolean,
    voiceOn: Boolean,
    toggleVoice: () -> Unit,
    toggleOverview: () -> Unit,
    follow: () -> Unit,
    onTrip: () -> Unit,
    onSearch: () -> Unit,
    onReport: () -> Unit, onWrong: (() -> Unit)? = null,
    onEnd: () -> Unit,
    onDone: () -> Unit,
    onFaster: (Boolean) -> Unit,
    music: (@Composable () -> Unit)?,
    phoneOnRight: Boolean,
    mic: Mic?,
    dashcam: Dashcam?, moved: Boolean = false,
    report: (String, Rect?) -> Unit,
) {
    val c = LocalDmColors.current
    val show = LocalDriveShow.current
    val stage = rememberStage(show.nearTurn, s, ui.speedMph)
    val atTurn = stage == DriveStage.Turn && !overview && mic?.listening != true && ui.faster == null
    // A tap or a swipe on the turn card looks at the turns after it. Back by itself, and never when the turn itself is close.
    val more = if (s == null || step == null || s.arrived || s.offRoute || s.turnRound) 0 else ui.steps.size - 1 - s.stepIndex
    val busy = s != null && s.toStepM < maxOf(150.0, ui.speedMph * 0.447 * 12)
    var peek by remember { mutableStateOf(0) }
    LaunchedEffect(s?.stepIndex, busy, more == 0) { peek = 0 }
    LaunchedEffect(peek) { if (peek > 0) { delay(6000); peek = 0 } }
    val panel: @Composable (Modifier, Shape, PaddingValues) -> Unit = { m, shape, room ->
        val touch = if (more <= 0 || busy) m else m
            .pointerInput(more) { detectTapGestures { peek = if (peek < more) peek + 1 else 0 } }
            .pointerInput(more) {
                var dx = 0f
                detectHorizontalDragGestures(onDragStart = { dx = 0f }, onDragEnd = {
                    if (dx < -40.dp.toPx()) peek = minOf(peek + 1, more) else if (dx > 40.dp.toPx()) peek = maxOf(peek - 1, 0)
                }) { _, by -> dx += by }
            }
        val next = if (peek > 0 && s != null && !busy) ui.steps.getOrNull(s.stepIndex + peek) else null
        if (next != null && s != null) PeekPanel(next, next.atM - s.alongM, peek, touch.reportBox("turn", report), shape, room)
        else GuidancePanel(ui, s, step, then, destinationName, stage, touch.reportBox("turn", report), shape, room)
    }
    // Moved by hand or looking at the whole way: back to the car. Following it already: the next way the map can lie.
    val compass: @Composable () -> Unit = { if (atTurn) Gone("compass", report) else Compass(if (show.north) 0.0 else ui.headingDeg, Modifier.reportBox("compass", report)) { if (!overview) show.onCompass(); follow() } }
    val film: @Composable () -> Unit = { if (dashcam != null && atTurn) Gone("film", report) else if (dashcam != null) KeepButton(dashcam, Modifier.reportBox("film", report)) }
    // Under the compass, beside the map buttons: no room is taken from anything.
    val compassAndFilm: @Composable () -> Unit = { Column(verticalArrangement = Arrangement.spacedBy(10.dp)) { compass(); film() } }
    // The speed, and beside it the one warning that matters most now.
    val warning = if (s == null || s.arrived || ui.gpsLost) null else warningFor(s, show.quiet, com.drivemate.app.data.schoolTime(java.time.LocalDateTime.now())) { d ->
        // Standing still, a crossing or a bump ahead is no news any more.
        ui.speedMph >= 2 || (d != com.drivemate.app.data.Danger.Small && d != com.drivemate.app.data.Danger.Bump && d != com.drivemate.app.data.Danger.Spot)
    }
    // The calm screen says one thing at a time: a warning before all else, then the first of these.
    val oneLine: @Composable () -> Unit = {
        val line = when {
            atTurn && !ui.gpsLost && !ui.gpsOff && !ui.gpsDenied -> null
            mic?.listening == true -> "Listening…" to c.text
            ui.gpsOff -> "Location is off: turn it on to keep your place" to c.caution
            ui.gpsDenied -> "Location permission is off: allow it in Settings" to c.caution
            ui.gpsLost && ui.track == com.drivemate.app.engine.GpsFilter.Track.Tracked -> "No GPS signal: estimating your position" to c.caution
            ui.track.words.isNotEmpty() -> ui.track.words to c.caution
            warning != null || ui.faster != null || s?.arrived == true -> null
            ui.limitText != null -> "${ui.limitText} on this route" to c.alarm
            ui.notice != null -> ui.notice to c.caution
            s != null && nowMs < ui.newRouteUntil -> "New route" to c.text
            dashcam?.line != null -> dashcam.line to c.text
            (ui.speedMph < 45 || s?.stepIndex == 0) && (s?.toStepM ?: 1e9) > 300.0 -> ui.weather.firstOrNull()?.let { it.text to c.caution }
            else -> null
        }
        if (line != null) StatusLine(line.first, line.second)
    }
    val pill: @Composable () -> Unit = {
        if (warning != null) WarningPill(warning, Modifier.reportBox("warning", report))
        else DisposableEffect(Unit) { report("warning", null); onDispose {} }
    }
    val messages: @Composable (Modifier, Boolean) -> Unit = { m, withWarning ->
        Column(m, verticalArrangement = Arrangement.spacedBy(8.dp)) {
            // Upright it is right under the turn card, where the eyes are, and never on top of the car.
            if (withWarning) pill()
            if (show.calm) oneLine() else {
            if (mic?.listening == true) StatusLine("Listening…", c.text)
            if (ui.state?.arrived != true && (ui.speedMph < 45 || ui.state?.stepIndex == 0) && (ui.state?.toStepM ?: 1e9) > 300.0) ui.weather.firstOrNull()?.let { StatusLine(it.text, c.caution) }
            ui.notice?.let { StatusLine(it, c.caution) }
            if (ui.limitText != null && ui.state?.arrived != true) StatusLine("${ui.limitText} on this route", c.alarm)
            when {
                ui.gpsOff -> StatusLine("Location is off: turn it on to keep your place", c.caution)
                ui.gpsDenied -> StatusLine("Location permission is off: allow it in Settings", c.caution)
                ui.gpsLost && ui.track == com.drivemate.app.engine.GpsFilter.Track.Tracked -> StatusLine("No GPS signal: estimating your position", c.caution)
                ui.track.words.isNotEmpty() -> StatusLine(ui.track.words, c.caution)
                s != null && nowMs < ui.newRouteUntil -> StatusLine("New route", c.text)
            }
            if (!atTurn) dashcam?.line?.let { StatusLine(it, c.text) }
            }
            ui.faster?.let { FasterCard(it, onFaster) }
            if (s?.offRoute == true && LocalDriveShow.current.manual) Button(
                onClick = { onFaster(true) }, modifier = Modifier.heightIn(min = 60.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction),
            ) { Text("New route from here", fontSize = 18.sp, fontWeight = FontWeight.Bold) }
            if (overview && s != null && step != null && !s.arrived) RoadAhead(ui, s)
            if (s?.arrived == true && onParking != null) {
                Button(
                    onClick = onParking, modifier = Modifier.heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction),
                ) { Text("Parking near here", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            }
            // There already: nothing to ask, as the cross does.
            if (s?.arrived == true) Button(
                onClick = onDone, modifier = Modifier.heightIn(min = 52.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction),
            ) { Text("Done", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
        }
    }
    val tools: @Composable (Boolean) -> Unit = { inARow ->
        val keys: @Composable () -> Unit = {
            when {
                show.alertsOnly == null -> MapButton(if (voiceOn) Glyph.Sound else Glyph.Muted, if (voiceOn) "Mute" else "Unmute", toggleVoice)
                !voiceOn -> MapButton(Glyph.Muted, "Nothing is said. Tap for all directions", toggleVoice)
                show.alertsOnly -> MapButton(Glyph.Alert, "Only warnings are said. Tap to mute", toggleVoice)
                else -> MapButton(Glyph.Sound, "Directions are said. Tap for warnings only", toggleVoice)
            }
            if (mic != null) MapButton(Glyph.Mic, if (mic.listening) "Listening" else "Talk to DriveMate", mic.tap)
            MapButton(if (overview || moved) Glyph.Recentre else Glyph.Route, if (overview || moved) "Recentre" else "Overview", toggleOverview)
        }
        if (show.calm) MoreKeys(
            Modifier.reportBox("tools", report), voiceOn, show.alertsOnly, toggleVoice, mic, overview || moved, toggleOverview, onReport, onSearch, dashcam, wrong = onWrong,
            mapWay = { if (!overview) show.onCompass(); follow() },
        )
        else if (atTurn && !moved) Gone("tools", report)
        else if (inARow) Row(Modifier.reportBox("tools", report), horizontalArrangement = Arrangement.spacedBy(10.dp)) { keys() }
        else Column(Modifier.reportBox("tools", report), verticalArrangement = Arrangement.spacedBy(10.dp)) { keys() }
    }
    val dial: @Composable () -> Unit = {
        if (show.speed || show.limit) SpeedDial(ui, s, Modifier.reportBox("speed", report))
        else DisposableEffect(Unit) { report("speed", null); onDispose {} }
    }
    val bar: @Composable (Shape, PaddingValues, Boolean) -> Unit = { shape, room, low -> TripBar(ui, s, onTrip, onSearch, onEnd, Modifier.reportBox("arrival", report), shape, room, low) }

    // The whole drive on one line under the map buttons, on their side: only where it has room, and never over anything else.
    val rail: @Composable (Modifier) -> Unit = { m ->
        BoxWithConstraints(m, contentAlignment = if (phoneOnRight) Alignment.BottomStart else Alignment.BottomEnd) {
            val r = ui.rail
            if (!show.calm && !atTurn && r != null && s != null && s.onRoute && !s.arrived && !s.offRoute && !overview && maxHeight >= RAIL_LEAST)
                RouteRail(r, Modifier.height(minOf(maxHeight, 380.dp)).reportBox("rail", report))
            else DisposableEffect(Unit) { report("rail", null); onDispose {} }
        }
    }

    // The music is out of the way well before anything has to be done.
    val calm = s != null && (s.arrived || (!s.offRoute && !s.turnRound && s.toStepM > maxOf(300.0, ui.speedMph * 0.447 * 15)))
    val strip: @Composable (Boolean) -> Unit = { room ->
        if (music != null && calm && room && !overview) Box(Modifier.fillMaxWidth().reportBox("music", report)) { music() }
        else DisposableEffect(Unit) { report("music", null); onDispose {} }
    }

    // The turn card and the trip bar go to the edges of the glass, their words clear of the clock, the camera hole and the phone's keys.
    val room = WindowInsets.systemBars.union(WindowInsets.displayCutout).asPaddingValues()
    val dir = LocalLayoutDirection.current
    val top = room.calculateTopPadding()
    val bottom = room.calculateBottomPadding()
    val leftIn = room.calculateLeftPadding(dir)
    val rightIn = room.calculateRightPadding(dir)
    BoxWithConstraints(Modifier.fillMaxSize()) {
        if (maxWidth > maxHeight) {
            // A phone on its side, or a wide screen: what to do on the left, the map to its right.
            val edge = if (phoneOnRight) rightIn else leftIn
            val left = minOf((maxWidth - edge) * 0.44f, 430.dp) + edge
            // A phone on its side has no height for a message between the turn and the trip: it goes under the map buttons.
            val low = maxHeight < 440.dp
            val near = if (phoneOnRight) Alignment.TopStart else Alignment.TopEnd // the map's side
            val clear = Modifier.padding(top = top + 10.dp, bottom = bottom + 10.dp, start = if (phoneOnRight) leftIn + 10.dp else 0.dp, end = if (phoneOnRight) 0.dp else rightIn + 10.dp)
            if (low) messages(Modifier.align(near).then(clear).padding(top = if (show.calm) KEY + 10.dp else 62.dp).width(minOf(maxWidth - left - 20.dp - (if (phoneOnRight) leftIn else rightIn), 420.dp)), false)
            val sides = if (phoneOnRight) PaddingValues(end = rightIn) else PaddingValues(start = leftIn)
            Column(Modifier.align(if (phoneOnRight) Alignment.TopEnd else Alignment.TopStart).width(left).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                panel(Modifier, if (phoneOnRight) RoundedCornerShape(bottomStart = 22.dp) else RoundedCornerShape(bottomEnd = 22.dp),
                    if (phoneOnRight) PaddingValues(top = top, end = rightIn) else PaddingValues(top = top, start = leftIn))
                if (!low) messages(Modifier.fillMaxWidth().padding(sides).padding(horizontal = 10.dp), false)
                Spacer(Modifier.weight(1f))
                Box(Modifier.padding(sides).padding(horizontal = 10.dp)) { strip(!low) }
                bar(if (phoneOnRight) RoundedCornerShape(topStart = 22.dp) else RoundedCornerShape(topEnd = 22.dp),
                    if (phoneOnRight) PaddingValues(bottom = bottom, end = rightIn) else PaddingValues(bottom = bottom, start = leftIn), low)
            }
            // Side by side where a message goes under them: the line then has their height too, but no room beside an offer or a message.
            val keys = if (show.calm) 1 else if (mic == null) 2 else 3
            val said = low && (ui.faster != null || ui.gpsOff || ui.gpsDenied || ui.gpsLost || ui.limitText != null || ui.notice != null || ui.weather.isNotEmpty() || nowMs < ui.newRouteUntil || mic?.listening == true || dashcam?.line != null)
            // On its side the compass has a message under it: the film button goes in the row, or by the speed where the row is full.
            val inTheRow = maxWidth - left - (if (phoneOnRight) leftIn else rightIn) - 20.dp >= 62.dp * (keys + 2)
            val large = LocalDensity.current.fontScale
            if (!said) rail(Modifier.align(near).then(clear).padding(top = 52.dp * (if (low) 1 else keys) + 10.dp * (if (low) 1 else keys), bottom = 58.dp * maxOf(1f, large) + 16.dp).fillMaxHeight())
            else DisposableEffect(Unit) { report("rail", null); onDispose {} }
            Row(Modifier.align(near).then(clear), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                if (!show.calm) { if (low) { compass(); if (inTheRow) film() } else compassAndFilm() }
                tools(low) // side by side where a message goes under them
            }
            Row(Modifier.align(if (phoneOnRight) Alignment.BottomStart else Alignment.BottomEnd).then(clear).widthIn(max = maxWidth - left - 10.dp), verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Box(Modifier.weight(1f, fill = false)) { pill() }
                if (!show.calm && low && !inTheRow) film()
                dial()
            }
        } else Column(Modifier.fillMaxSize(), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            val sides = Modifier.fillMaxWidth().padding(start = leftIn + 10.dp, end = rightIn + 10.dp)
            panel(Modifier, RoundedCornerShape(bottomStart = 22.dp, bottomEnd = 22.dp), PaddingValues(top = top, start = leftIn, end = rightIn))
            messages(sides, true)
            rail(sides.weight(1f))
            // The buttons are down here, counted from the bottom, where the hand is: they stay where they are whatever the turn's card does.
            Row(sides, horizontalArrangement = Arrangement.SpaceBetween, verticalAlignment = Alignment.Bottom) {
                if (phoneOnRight) tools(false) else if (!show.calm) compassAndFilm() else Spacer(Modifier.width(1.dp))
                if (!phoneOnRight) tools(false) else if (!show.calm) compassAndFilm()
            }
            Row(sides.heightIn(min = 68.dp), verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                dial()
            }
            // Its room is kept while the music is away near a turn, for the same reason.
            Box(sides.heightIn(min = if (music != null && this@BoxWithConstraints.maxHeight >= 620.dp) MUSIC_ROOM else 0.dp)) { strip(this@BoxWithConstraints.maxHeight >= 620.dp) }
            bar(RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp), PaddingValues(bottom = bottom, start = leftIn, end = rightIn), this@BoxWithConstraints.maxHeight < 700.dp)
        }
    }
}

/** Not on the screen now: the map may use its place, which stays free so that nothing else moves. */
@Composable
private fun Gone(key: String, report: (String, Rect?) -> Unit) {
    DisposableEffect(Unit) { report(key, null); onDispose {} }
    Box(Modifier.size(52.dp))
}

/** How high the strip with the music is. */
private val MUSIC_ROOM = 60.dp
