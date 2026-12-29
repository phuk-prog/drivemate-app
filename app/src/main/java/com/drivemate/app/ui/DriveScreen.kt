package com.drivemate.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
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
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.ui.platform.LocalLayoutDirection
import com.drivemate.app.ui.theme.Brand
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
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
import androidx.compose.material3.LocalTextStyle
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import com.drivemate.app.engine.Search
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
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
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Density
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Engine
import com.drivemate.app.engine.Navigation
import com.drivemate.app.map.DriveMap
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.RouteMarkers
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

/** The limit's sign, or a grey ring where the map does not know the limit: an empty place would look as if there were none. */
@Composable
internal fun LimitOrNone(mph: Int, size: Int) {
    if (mph > 0) return Box(Modifier.background(Color.White, CircleShape).padding(2.dp)) { LimitSign(mph, size) }
    Box(
        Modifier.size((size + 4).dp).background(Color.White, CircleShape).border((size / 9).dp, Color(0xFF94A3B8), CircleShape).semantics { contentDescription = "Speed limit not known" },
        contentAlignment = Alignment.Center,
    ) { Text("?", color = Color(0xFF475569), fontSize = (size * 0.42).sp, fontWeight = FontWeight.Bold) }
}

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
        follow = { map.follow() },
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
                    me.takeIf { maxHeight >= 560.dp && me.right < maxWidth.toPx() - gap && listOf("warning", "arrival", "music").none { k -> boxes[k]?.overlaps(me) == true } }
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
            toggleOverview = { overview = !overview; if (!overview) follow() },
            follow = { overview = false; follow() },
            onTrip = { stopSearch = false; ending = false; tripSheet = true },
            onSearch = { stopSearch = true; ending = false; tripSheet = true },
            onWrong = report.wrong?.let { keep -> { keep(""); Unit } },
            onReport = { stopSearch = false; ending = false; reporting = true; tripSheet = true },
            onEnd = { stopSearch = false; ending = true; tripSheet = true }, onDone = onEnd, onFaster = onFaster, music = music, phoneOnRight = phoneOnRight, mic = mic, dashcam = dashcam,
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

/** How much smaller, if at all, [parts] in one line must be to fit [width] with [gaps] between them: every word stays whole. */
@Composable
private fun shrinkToFit(width: Dp, gaps: Dp, parts: List<Pair<String, TextStyle>>): Float {
    val measurer = rememberTextMeasurer()
    val base = LocalTextStyle.current
    val room = with(LocalDensity.current) { (width - gaps).toPx() }
    var k = 1f
    while (k > 0.6f && parts.sumOf { (t, s) -> measurer.measure(t, base.merge(s).let { it.copy(fontSize = it.fontSize * k) }, maxLines = 1, softWrap = false).size.width + 1 } > room) k -= 0.05f
    return k
}

/** One line that gets smaller rather than lose its end. */
@Composable
private fun OneLine(text: String, color: Color, size: Int, line: Int, weight: FontWeight) = BoxWithConstraints {
    val k = shrinkToFit(maxWidth, 0.dp, listOf(text to TextStyle(fontSize = size.sp, fontWeight = weight)))
    Text(text, color = color, fontSize = size.sp * k, lineHeight = line.sp, fontWeight = weight, maxLines = 1, overflow = TextOverflow.Ellipsis)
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
    dashcam: Dashcam?,
    report: (String, Rect?) -> Unit,
) {
    val c = LocalDmColors.current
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
        else GuidancePanel(ui, s, step, then, destinationName, touch.reportBox("turn", report), shape, room)
    }
    val show = LocalDriveShow.current
    // Moved by hand or looking at the whole way: back to the car. Following it already: the next way the map can lie.
    val compass: @Composable () -> Unit = { Compass(if (show.north) 0.0 else ui.headingDeg, Modifier.reportBox("compass", report)) { if (!overview) show.onCompass(); follow() } }
    val film: @Composable () -> Unit = { if (dashcam != null) KeepButton(dashcam, Modifier.reportBox("film", report)) }
    // Under the compass, beside the map buttons: no room is taken from anything.
    val compassAndFilm: @Composable () -> Unit = { Column(verticalArrangement = Arrangement.spacedBy(10.dp)) { compass(); film() } }
    // The speed, and beside it the one warning that matters most now.
    val warning = if (s == null || s.arrived || ui.gpsLost) null else warningFor(s, show.quiet, com.drivemate.app.data.schoolTime(java.time.LocalDateTime.now()))
        ?: ui.differs.firstOrNull { it.fromM - s.alongM in 0.0..300.0 }?.takeIf { com.drivemate.app.data.Alert.MapsDiffer !in show.quiet }?.let { differsWarning(it.what) }
    // The calm screen says one thing at a time: a warning before all else, then the first of these.
    val oneLine: @Composable () -> Unit = {
        val line = when {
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
    val messages: @Composable (Modifier) -> Unit = { m ->
        Column(m, verticalArrangement = Arrangement.spacedBy(8.dp)) {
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
            dashcam?.line?.let { StatusLine(it, c.text) }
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
            MapButton(if (overview) Glyph.Recentre else Glyph.Route, if (overview) "Recentre" else "Overview", toggleOverview)
        }
        if (show.calm) MoreKeys(
            Modifier.reportBox("tools", report), voiceOn, show.alertsOnly, toggleVoice, mic, overview, toggleOverview, onReport, onSearch, dashcam, wrong = onWrong,
            mapWay = { if (!overview) show.onCompass(); follow() },
        )
        else if (inARow) Row(Modifier.reportBox("tools", report), horizontalArrangement = Arrangement.spacedBy(10.dp)) { keys() }
        else Column(Modifier.reportBox("tools", report), verticalArrangement = Arrangement.spacedBy(10.dp)) { keys() }
    }
    val pill: @Composable () -> Unit = {
        if (warning != null) WarningPill(warning, Modifier.reportBox("warning", report))
        else DisposableEffect(Unit) { report("warning", null); onDispose {} }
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
            if (!show.calm && r != null && s != null && s.onRoute && !s.arrived && !s.offRoute && !overview && maxHeight >= RAIL_LEAST)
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
            if (low) messages(Modifier.align(near).then(clear).padding(top = if (show.calm) KEY + 10.dp else 62.dp).width(minOf(maxWidth - left - 20.dp - (if (phoneOnRight) leftIn else rightIn), 420.dp)))
            val sides = if (phoneOnRight) PaddingValues(end = rightIn) else PaddingValues(start = leftIn)
            Column(Modifier.align(if (phoneOnRight) Alignment.TopEnd else Alignment.TopStart).width(left).fillMaxHeight(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                panel(Modifier, if (phoneOnRight) RoundedCornerShape(bottomStart = 22.dp) else RoundedCornerShape(bottomEnd = 22.dp),
                    if (phoneOnRight) PaddingValues(top = top, end = rightIn) else PaddingValues(top = top, start = leftIn))
                if (!low) messages(Modifier.fillMaxWidth().padding(sides).padding(horizontal = 10.dp))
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
            // Under the panel, never over it: the compass, any message, and the map buttons.
            Row(sides, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                if (phoneOnRight) tools(false) else if (!show.calm) compassAndFilm()
                messages(Modifier.weight(1f))
                if (!phoneOnRight) tools(false) else if (!show.calm) compassAndFilm()
            }
            rail(sides.weight(1f))
            Row(sides, verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                dial()
                pill()
            }
            Box(sides) { strip(this@BoxWithConstraints.maxHeight >= 620.dp) }
            bar(RoundedCornerShape(topStart = 22.dp, topEnd = 22.dp), PaddingValues(bottom = bottom, start = leftIn, end = rightIn), this@BoxWithConstraints.maxHeight < 700.dp)
        }
    }
}

/**
 * What to do next, in one panel: the turn, and in a strip along the bottom edge the turn after it and the lanes. DriveMate sapphire to the top of the glass, with the distance as the biggest thing on the screen.
 */
@Composable
private fun GuidancePanel(
    ui: DriveController.Ui, s: Navigation.State?, step: Navigation.Step?, then: Navigation.Step?,
    destinationName: String, modifier: Modifier, shape: Shape, /** The clock and the camera hole: the card is behind them, its words are not. */ room: PaddingValues,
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
        if (pass != null) PassRow(pass, s, step)
        else {
            TurnRow(ui, s, step, destinationName)
            if (!ui.gpsLost && hasGantry(s, step)) Box(Modifier.padding(start = 12.dp, end = 12.dp, bottom = 10.dp)) {
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Gantry(s, step)
                    // Only on a tall screen, close to, and with lanes that the map really has.
                    val lanes = if (s.showLanes(ui.unsure)) step.lanesAt(s.laneStage) else null
                    if (lanes != null && s.toStepM <= 500 && hasJunctionPicture(lanes) && androidx.compose.ui.platform.LocalConfiguration.current.run { screenHeightDp >= 720 && screenWidthDp < screenHeightDp })
                        JunctionPicture(lanes, right = step.type == Navigation.Maneuver.ExitRight || step.type == Navigation.Maneuver.KeepRight, motorway = s.roadRefStyle == Navigation.RefStyle.Motorway)
                }
            }
        }
        if (!ui.gpsLost && s.onRoute && to < countdownFromM(ui.speedMph * 0.447)) CountdownBar(if (pass != null) -1 - s.passIndex else s.stepIndex, to, countdownFromM(ui.speedMph * 0.447))
        // C1, C4: the turn after this one, and not the arrival. Past a junction to go straight through, the turn itself is the one after.
        val after = (if (pass != null) step.takeIf { pass.ring == 0 } else then)?.takeIf { it.type != Navigation.Maneuver.Arrive }
        LowerStrip(after, if (pass != null) s.toStepM - s.toPassM else s.thenGapM, painted, (1 - to / maxOf(s.laneRangeM, 1.0)).toFloat())
    }
}

/** A turn further on, looked at from the turn card: [n] turns after the next one, [inM] metres from the car. */
@Composable
private fun PeekPanel(step: Navigation.Step, inM: Double, n: Int, modifier: Modifier, shape: Shape, room: PaddingValues) {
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
private fun CountdownBar(key: Int, toM: Double, start: Double) {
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
private const val NOW_M = 14.0

/** The distance to a turn, which only gets shorter: a position that slips back a little does not make the number jump about. */
@Composable
private fun countdownText(key: Int, toM: Double, arrive: Boolean): String {
    val least = remember(key) { doubleArrayOf(toM) }
    least[0] = if (toM > least[0] + 40) toM else minOf(least[0], toM)
    return if (least[0] <= NOW_M && !arrive) "Now" else turnDistanceText(least[0])
}

/** From how far out the bar shows: some 20 seconds, and never less than lane range in town. */
internal fun countdownFromM(speedMps: Double): Double = (speedMps * 20).coerceIn(200.0, 800.0)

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
private fun LowerStrip(then: Navigation.Step?, gapM: Double, lanes: Navigation.Lanes?, /** 0 far off, 1 at the junction. */ near: Float) {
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
            then == null -> LaneStrip(lanes, Modifier.fillMaxWidth(), near, 56.dp)
            beside -> Row(Modifier.fillMaxWidth().height(androidx.compose.foundation.layout.IntrinsicSize.Min), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.width(left)) { next() }
                Spacer(Modifier.weight(1f))
                Box(Modifier.width(1.dp).fillMaxHeight().background(look.quiet.copy(alpha = 0.35f)))
                Spacer(Modifier.width(10.dp))
                val each = minOf((this@BoxWithConstraints.maxWidth - left - 22.dp - 6.dp * (n - 1)) / n, 44.dp)
                LanesInARow(lanes, near, each, 6.dp)
            }
            else -> Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                next()
                LaneStrip(lanes, Modifier.fillMaxWidth(), near, 48.dp)
            }
        }
    }
}

/** Straight through a junction where some lanes leave the road: how far, and what to stay on. The strip under it has the lanes and the next turn. */
@Composable
private fun PassRow(pass: Navigation.Pass, s: Navigation.State, step: Navigation.Step) {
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
private fun Gantry(s: Navigation.State, step: Navigation.Step) {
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
            Text(step.towards, color = Color.White, fontSize = 21.sp, lineHeight = 25.sp, fontWeight = FontWeight.Bold, maxLines = 2, overflow = TextOverflow.Ellipsis)
        }
    }
}

@Composable
private fun TurnRow(ui: DriveController.Ui, s: Navigation.State, step: Navigation.Step, destinationName: String) {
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
        cruise -> "Continue on ${s.roadRef}"
        arrive -> when {
            step.text.endsWith("on the left") -> "Arrive, on your left"
            step.text.endsWith("on the right") -> "Arrive, on your right"
            else -> "Arrive"
        }
        exit -> (if (s.roadRef.isBlank()) "Take exit" else "Leave ${s.roadRef}") + junction
        keep -> (if (type == Navigation.Maneuver.KeepLeft) "Keep left" else "Keep right") + junction
        ring && step.roundaboutExit > 0 -> "" // the number is in the ring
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
            ring && step.roundaboutExit > 0 -> RoundaboutIcon(step, look.ink, 82.dp)
            else -> ManeuverIcon(if (cruise) Navigation.Maneuver.Continue else type, if (cruise) 0.0 else step.turnDeg,
                look.ink, 68.dp, step.text, step.ringArmsDeg, step.ringExitDeg)
        }
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            OneLine(countdownText(s.stepIndex, s.toStepM, arrive), look.ink, 42, 46, FontWeight.Bold)
            if (action.isNotBlank()) Text(action, color = look.ink, fontSize = 20.sp, fontWeight = FontWeight.Bold, maxLines = 2, overflow = TextOverflow.Ellipsis)
            if (!cruise && (ui.gpsLost || !hasGantry(s, step))) {
                val label = when {
                    arrive -> destinationName
                    exit || keep -> road
                    else -> road.ifBlank { step.towards }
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
        }
    }
}

/** North on the map as it lies: the red half points to it. */
@Composable
private fun Compass(headingDeg: Double, modifier: Modifier, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(
        modifier.size(52.dp).clip(CircleShape).background(c.surface).border(1.5.dp, c.surfaceLine, CircleShape)
            .clickable(onClick = onClick).semantics { contentDescription = "Compass" },
        contentAlignment = Alignment.Center,
    ) {
        Canvas(Modifier.size(30.dp).rotate(-headingDeg.toFloat())) {
            val w = size.width
            fun half(tip: Float) = Path().apply { moveTo(w / 2, tip); lineTo(w * 0.68f, w / 2); lineTo(w * 0.32f, w / 2); close() }
            drawPath(half(0f), RoadSign.limitRing)
            drawPath(half(w), c.textMuted)
        }
    }
}

@Composable
private fun MapButton(g: Glyph, description: String, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(
        Modifier.size(52.dp).clip(CircleShape).background(c.surface).border(1.5.dp, c.surfaceLine, CircleShape)
            .clickable(onClick = onClick).semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) { GlyphIcon(g, c.text, 27.dp) }
}

/** A finger finds this without a look. */
private val KEY = 76.dp

/**
 * The calm screen's one button. A tap opens the few things worth doing on the way, large and with their names; they go again after one is
 * pressed, or by themselves.
 */
@Composable
private fun MoreKeys(
    modifier: Modifier, voiceOn: Boolean, alertsOnly: Boolean?, toggleVoice: () -> Unit, mic: Mic?, overview: Boolean, toggleOverview: () -> Unit,
    onReport: () -> Unit, onSearch: () -> Unit, dashcam: Dashcam?, /** Keeps the last two minutes. */ wrong: (() -> Unit)?, mapWay: () -> Unit,
) {
    val c = LocalDmColors.current
    var open by remember { mutableStateOf(false) }
    var touched by remember { mutableStateOf(0) }
    LaunchedEffect(open, touched) { if (open) { delay(8000); open = false } }
    @Composable fun key(g: Glyph, name: String, says: String = name, stays: Boolean = false, onClick: () -> Unit) = Column(
        Modifier.size(KEY).clip(RoundedCornerShape(20.dp)).background(c.surface).border(1.5.dp, c.surfaceLine, RoundedCornerShape(20.dp))
            .clickable { if (stays) touched++ else open = false; onClick() }.semantics { contentDescription = says },
        horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center,
    ) {
        GlyphIcon(g, c.text, 30.dp)
        Text(name, color = c.text, fontSize = 13.sp, lineHeight = 15.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
    if (!open) Box(modifier) {
        // Looking at the whole way: the same button brings the car back.
        if (overview) key(Glyph.Recentre, "Back", "Recentre") { toggleOverview() }
        else Box(
            Modifier.size(KEY).clip(CircleShape).background(c.surface).border(2.dp, c.surfaceLine, CircleShape).clickable { open = true }.semantics { contentDescription = "More" },
            contentAlignment = Alignment.Center,
        ) { GlyphIcon(if (!voiceOn) Glyph.Muted else Glyph.Plus, c.text, 34.dp) }
    } else FlowRow(modifier.widthIn(max = KEY * 3 + 16.dp), horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        key(if (!voiceOn) Glyph.Muted else if (alertsOnly == true) Glyph.Alert else Glyph.Sound, if (!voiceOn) "Muted" else if (alertsOnly == true) "Warnings" else "Voice",
            if (!voiceOn) "Nothing is said. Tap for all directions" else if (alertsOnly == true) "Only warnings are said. Tap to mute" else "Directions are said. Tap to say less", stays = true, onClick = toggleVoice)
        key(Glyph.Route, "Overview") { toggleOverview() }
        key(Glyph.Alert, "Report", "Report something here", onClick = onReport)
        if (wrong != null) key(Glyph.Close, "Wrong", "That direction was wrong. Keep the last two minutes", onClick = wrong)
        key(Glyph.Search, "Add stop", "Add a stop", onClick = onSearch)
        if (mic != null) key(Glyph.Mic, "Talk", "Talk to DriveMate", onClick = mic.tap)
        key(Glyph.Layers, "Map view", "Turn or tilt the map", stays = true, onClick = mapWay)
        if (dashcam != null) key(Glyph.Film, "Keep film", "Keep the last minutes of video", onClick = dashcam.keep)
        key(Glyph.Back, "Close") {}
    }
}

/** Keeps the last minutes of video. The green dot: it is filming now. */
@Composable
private fun KeepButton(cam: Dashcam, modifier: Modifier) {
    val c = LocalDmColors.current
    Box(modifier) {
        MapButton(Glyph.Film, if (cam.filming) "Keep the last minutes of video. Dashcam is recording" else "Keep the last minutes of video. Dashcam is not recording", cam.keep)
        if (cam.filming) Box(Modifier.align(Alignment.TopEnd).size(14.dp).background(c.surface, CircleShape).padding(2.dp).background(c.ok, CircleShape))
    }
}

/** Overview: the next two decisions after this one. */
@Composable
private fun RoadAhead(ui: DriveController.Ui, s: Navigation.State) {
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

/** A faster way round: two big buttons, and it goes by itself if the driver does nothing (which means stay). */
@Composable
private fun FasterCard(f: DriveController.FasterWay, onFaster: (Boolean) -> Unit) {
    val c = LocalDmColors.current
    Column(
        Modifier.widthIn(max = 420.dp).clip(RoundedCornerShape(20.dp)).background(c.surface).border(2.dp, c.route, RoundedCornerShape(20.dp)).padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        val mins = f.savesS?.let { (it / 60).toInt() }?.takeIf { it >= 1 }
        Text(if (f.closed) "Road closed ahead" else "Faster way", color = c.text, fontSize = 20.sp, lineHeight = 24.sp, fontWeight = FontWeight.Bold)
        Text(if (f.closed) "There is a way round" + (mins?.let { ", $it min quicker" } ?: "") else "Saves about $mins min", color = c.text, fontSize = 17.sp)
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            for ((yes, label) in listOf(true to "Take it", false to "Stay")) Box(
                Modifier.weight(1f).heightIn(min = 60.dp).clip(RoundedCornerShape(16.dp)).background(if (yes) c.action else c.surfaceLine)
                    .clickable { onFaster(yes) }, contentAlignment = Alignment.Center,
            ) { Text(label, color = if (yes) c.onAction else c.text, fontSize = 19.sp, fontWeight = FontWeight.Bold) }
        }
    }
}

/** One warning: a [RouteMarkers] picture, a lower limit's sign or live trouble's sign, and its words. */
internal data class Warning(
    val kind: Int, val text: String, val limitMph: Int = 0, val urgent: Boolean = false,
    /** Live trouble: what it is ("Queue: crash"); [text] then says how far and how long. */
    val trouble: String = "", val closed: Boolean = false,
    /** A bend too tight for the speed: 2 sharp, 3 a hairpin; to the left below zero. */
    val bend: Int = 0,
    /** An average-speed section: the average so far as a part of its limit (1: just at it); below zero: not known. */
    val average: Float = -1f,
    /** For a screen reader, where the picture does not say it. */
    val name: String = "",
)

/** What it is, in words. */
internal val Warning.title: String get() = when {
    name.isNotEmpty() -> name
    trouble.isNotEmpty() -> "Trouble ahead"
    limitMph > 0 -> "Lower limit"
    bend != 0 -> "Sharp bend to the " + if (bend > 0) "right" else "left"
    kind == RouteMarkers.HUMP -> "Speed bump"
    else -> "Speed camera"
}

/**
 * The one warning to show now, most important first: live trouble close by, a camera, a lower limit, the average
 * speed being measured, live trouble further on, a speed bump. Traffic lights are drawn at the junction itself, so they need no words here.
 */
internal fun warningFor(
    s: Navigation.State, /** Left out by the driver. */ quiet: Set<com.drivemate.app.data.Alert> = emptySet(),
    /** Children are about now. */ school: Boolean = false,
): Warning? = when {
    s.trouble.isNotEmpty() && (s.roadClosed || com.drivemate.app.data.Alert.Trouble !in quiet) && s.troubleInM in 0.0..TROUBLE_NEAR_M -> troubleWarning(s)
    s.camerasAhead > 0 && s.nextCameraM in 0.0..CAMERA_M ->
        Warning(RouteMarkers.CAMERA, cameraDistanceText(s.nextCameraM), urgent = true)
    s.lowerLimitMph > 0 && com.drivemate.app.data.Alert.LowerLimit !in quiet -> Warning(0, turnDistanceText(s.lowerLimitInM), limitMph = s.lowerLimitMph)
    s.bendKind > 0 -> Warning(0, turnDistanceText(s.bendInM), urgent = s.bendKind >= 3, bend = if (s.bendRight) s.bendKind else -s.bendKind)
    com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = false) != null -> spotWarning(com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = false)!!)
    s.sectionActive -> Warning(RouteMarkers.CAMERA, sectionText(s), urgent = s.sectionLimitMph > 0 && s.sectionMph.roundToInt() > s.sectionLimitMph,
        average = if (s.sectionLimitMph > 0 && s.sectionMph > 0 && !s.sectionWaiting) (s.sectionMph / s.sectionLimitMph).toFloat() else -1f)
    s.trouble.isNotEmpty() && (s.roadClosed || com.drivemate.app.data.Alert.Trouble !in quiet) && s.troubleInM >= 0 -> troubleWarning(s)
    s.humpsAhead > 0 && com.drivemate.app.data.Alert.Bump !in quiet && s.nextHumpM in 0.0..HUMP_M -> Warning(RouteMarkers.HUMP, turnDistanceText(s.nextHumpM))
    com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = true) != null -> spotWarning(com.drivemate.app.data.RoadSpot.toShow(s.spots, quiet, school, later = true)!!)
    else -> null
}

/** The last of all: TomTom's map says something else of the road ahead. */
internal fun differsWarning(d: Navigation.Difference): Warning =
    Warning(RouteMarkers.DIFFERS, "TomTom: ${d.theirs} · Our map: ${d.ours}", name = "The maps differ. TomTom says ${d.theirs}, ours says ${d.ours}")

/** Its picture where there is one, else the sign for any other danger; always with its name, as nobody should have to guess. */
internal fun spotWarning(s: com.drivemate.app.data.RoadSpot): Warning = Warning(
    when (s.kind) {
        com.drivemate.app.data.RoadSpot.Kind.Crossing -> RouteMarkers.LEVEL_CROSSING
        com.drivemate.app.data.RoadSpot.Kind.RedLight -> RouteMarkers.SIGNAL
        com.drivemate.app.data.RoadSpot.Kind.School -> RouteMarkers.SCHOOL
        com.drivemate.app.data.RoadSpot.Kind.Hump -> RouteMarkers.HUMP
        else -> RouteMarkers.DANGER
    },
    "${s.words} · ${turnDistanceText(s.inM)}", urgent = s.kind.alert == com.drivemate.app.data.Alert.Size, name = s.words,
)

/**
 * The average so far and how much of the section is left. "About" when it could not be measured from the start: the cameras saw more of
 * it than the phone did. It is an estimate from GPS, never a promise.
 */
internal fun sectionText(s: Navigation.State): String {
    val left = if (s.sectionLeftM > 0) " · ${turnDistanceText(s.sectionLeftM)} left" else ""
    return when {
        s.sectionWaiting -> "Average: no signal$left"
        s.sectionMph <= 0 -> "Measuring average…"
        s.sectionWhole -> "Average ${s.sectionMph.roundToInt()} mph$left"
        else -> "Average about ${s.sectionMph.roundToInt()} mph$left"
    }
}

private fun troubleWarning(s: Navigation.State): Warning {
    val mins = (s.troubleDelayS / 60).roundToInt()
    return Warning(0, turnDistanceText(s.troubleInM) + if (mins >= 1) " · +$mins min" else "", urgent = true,
        trouble = s.trouble, closed = s.roadClosed)
}

private const val TROUBLE_NEAR_M = 804.672 // half a mile
private const val CAMERA_M = 804.672 // half a mile
private const val HUMP_M = 183.0     // 200 yards

/** As for turns: one way of saying how far, everywhere (decision 6 of 26 December 2026; it was in feet when close). */
internal fun cameraDistanceText(metres: Double): String = turnDistanceText(metres)

@Composable
internal fun WarningPill(w: Warning, modifier: Modifier) {
    val c = LocalDmColors.current
    val brush = remember { RouteMarkers.Brush() }
    val name = w.title
    Row(
        modifier.clip(RoundedCornerShape(50)).background(if (w.urgent) c.trafficSlow else c.surface)
            .border(1.5.dp, if (w.urgent) c.trafficSlow else c.surfaceLine, RoundedCornerShape(50))
            // Two lines are high enough by themselves: on a small phone the card would come up to the car.
            .padding(start = 10.dp, end = 18.dp, top = if (w.trouble.isNotEmpty()) 4.dp else 8.dp, bottom = if (w.trouble.isNotEmpty()) 4.dp else 8.dp)
            .semantics { contentDescription = name },
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        if (w.trouble.isNotEmpty()) TroubleSign(w.closed) else if (w.limitMph > 0) LimitSign(w.limitMph, 42) else if (w.bend != 0) BendSign(w.bend) else Canvas(Modifier.size(42.dp)) {
            drawIntoCanvas {
                RouteMarkers.draw(it.nativeCanvas, brush, w.kind, "", size.width / 2, size.height / 2, size.width * 0.92f, 255, false)
            }
        }
        val ink = if (w.urgent) Color(0xFF0B1B33) else c.text
        if (w.trouble.isEmpty()) {
            // Two things in one: a line each, or neither would be big enough to read.
            if (" · " in w.text) Column {
                for ((i, t) in w.text.split(" · ", limit = 2).withIndex()) OneLine(t, ink, 18 - 2 * i, 21 - 2 * i, FontWeight.Bold)
                if (w.average >= 0) AverageBar(w.average, ink)
            }
            else OneLine(w.text, ink, 20, 24, FontWeight.Bold)
        } else Column {
            OneLine(w.trouble, ink, 18, 21, FontWeight.Bold)
            OneLine(w.text, ink, 16, 19, FontWeight.SemiBold)
        }
    }
}

/** How the average stands against the limit: the mark near the end is the limit. */
@Composable
private fun AverageBar(share: Float, ink: Color) = Canvas(Modifier.padding(top = 4.dp).size(120.dp, 8.dp)) {
    val round = androidx.compose.ui.geometry.CornerRadius(size.height / 2)
    val limitAt = size.width * 0.8f
    drawRoundRect(ink.copy(alpha = 0.2f), cornerRadius = round)
    drawRoundRect(if (share > 1f) Color(0xFFD7261E) else Color(0xFF16A34A), size = androidx.compose.ui.geometry.Size((limitAt * share).coerceIn(size.height, size.width), size.height), cornerRadius = round)
    drawLine(ink, androidx.compose.ui.geometry.Offset(limitAt, -2.dp.toPx()), androidx.compose.ui.geometry.Offset(limitAt, size.height + 2.dp.toPx()), 2.5.dp.toPx())
}

/** The UK's bend sign: a red triangle with the way the road goes. */
@Composable
private fun BendSign(bend: Int) = Canvas(Modifier.size(42.dp)) {
    val w = size.width
    fun triangle(inset: Float) = androidx.compose.ui.graphics.Path().apply {
        moveTo(w / 2, w * 0.06f + inset * 1.9f)
        lineTo(w * 0.98f - inset * 1.6f, w * 0.92f - inset)
        lineTo(w * 0.02f + inset * 1.6f, w * 0.92f - inset)
        close()
    }
    drawPath(triangle(0f), RoadSign.limitRing)
    drawPath(triangle(w * 0.09f), Color.White)
    val side = if (bend > 0) 1f else -1f
    fun x(v: Float) = w * (0.5f + side * v)
    val ink = Color(0xFF111111)
    val line = androidx.compose.ui.graphics.drawscope.Stroke(w * 0.085f)
    val hairpin = kotlin.math.abs(bend) >= 3
    drawPath(androidx.compose.ui.graphics.Path().apply {
        moveTo(x(-0.09f), w * 0.8f)
        if (hairpin) { lineTo(x(-0.09f), w * 0.52f); cubicTo(x(-0.09f), w * 0.38f, x(0.12f), w * 0.38f, x(0.12f), w * 0.56f) }
        else { lineTo(x(-0.09f), w * 0.66f); quadraticTo(x(-0.09f), w * 0.5f, x(0.04f), w * 0.46f) }
    }, ink, style = line)
    val tip = if (hairpin) listOf(x(0.02f) to 0.55f, x(0.22f) to 0.55f, x(0.12f) to 0.72f) else listOf(x(0.0f) to 0.37f, x(0.05f) to 0.56f, x(0.17f) to 0.41f)
    drawPath(androidx.compose.ui.graphics.Path().apply {
        moveTo(tip[0].first, w * tip[0].second); lineTo(tip[1].first, w * tip[1].second); lineTo(tip[2].first, w * tip[2].second); close()
    }, ink)
}

/** As on UK roads: a red triangle for a danger, a red disc with a white bar for a closed road. */
@Composable
private fun TroubleSign(closed: Boolean) = Canvas(Modifier.size(42.dp)) {
    val w = size.width
    val red = RoadSign.limitRing
    if (closed) {
        drawCircle(Color.White, w * 0.48f)
        drawCircle(red, w * 0.44f)
        drawRect(Color.White, androidx.compose.ui.geometry.Offset(w * 0.2f, w * 0.42f), androidx.compose.ui.geometry.Size(w * 0.6f, w * 0.16f))
        return@Canvas
    }
    fun triangle(inset: Float) = androidx.compose.ui.graphics.Path().apply {
        moveTo(w / 2, w * 0.06f + inset * 1.9f)
        lineTo(w * 0.98f - inset * 1.6f, w * 0.92f - inset)
        lineTo(w * 0.02f + inset * 1.6f, w * 0.92f - inset)
        close()
    }
    drawPath(triangle(0f), red)
    drawPath(triangle(w * 0.1f), Color.White)
    drawRect(Color.Black, androidx.compose.ui.geometry.Offset(w * 0.465f, w * 0.38f), androidx.compose.ui.geometry.Size(w * 0.07f, w * 0.22f))
    drawCircle(Color.Black, w * 0.045f, androidx.compose.ui.geometry.Offset(w / 2, w * 0.68f))
}

/** A7, C6: the speed, and the limit's sign beside it. Red when over the limit. */
@Composable
private fun SpeedDial(ui: DriveController.Ui, s: Navigation.State?, modifier: Modifier) {
    val c = LocalDmColors.current
    val limit = if (ui.gpsLost) 0 else s?.speedLimitMph ?: 0
    val shape = RoundedCornerShape(50)
    val show = LocalDriveShow.current
    Row(
        modifier.heightIn(min = 64.dp).clip(shape).background(if (ui.overLimit) RoadSign.limitRing else c.surface)
            .border(2.dp, if (ui.overLimit) Color.White else c.surfaceLine, shape)
            .padding(start = 14.dp, end = if (limit > 0) 8.dp else 14.dp, top = 4.dp, bottom = 4.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        if (show.speed) Column(Modifier.widthIn(min = 38.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Text("${ui.speedMph}", color = if (ui.overLimit) Color.White else c.text, fontSize = 32.sp, lineHeight = 34.sp, fontWeight = FontWeight.Bold, maxLines = 1)
            Text("mph", color = if (ui.overLimit) Color.White else c.textMuted, fontSize = 13.sp, lineHeight = 14.sp, fontWeight = FontWeight.SemiBold)
        }
        // White round the red ring: it would be lost on the red of too fast.
        if (show.limit && (limit > 0 || (s != null && s.onRoute && !s.arrived && !ui.gpsLost))) LimitOrNone(limit, 44)
    }
}

/**
 * A13, A14, A18: how long is left in green, then the arrival time and distance; search on the left, ending the drive on the right. Down to
 * the bottom of the glass. A tap in the middle, or a pull up, opens the trip sheet.
 */
@Composable
private fun TripBar(
    ui: DriveController.Ui, s: Navigation.State?, onTrip: () -> Unit, onSearch: () -> Unit, onEnd: () -> Unit, modifier: Modifier, shape: Shape, room: PaddingValues,
    /** A small screen: time, arrival and distance in one line, or the bar would push the warning onto the car. */ low: Boolean,
) {
    val look = DriveLook.of(LocalDmColors.current.map)
    // With live traffic (online), the delay ahead is added.
    val secs = if (s?.arrived == true) 0.0 else (s?.remainingS ?: 0.0) + (ui.trafficDelayS ?: 0.0)
    val mins = (secs / 60).roundToInt().coerceAtLeast(if (secs > 0) 1 else 0)
    val open by rememberUpdatedState(onTrip)
    // Green while traffic costs little, amber, then red: by how much of the time left is delay.
    val late = ui.trafficDelayS ?: 0.0
    val pace = if (late < 120 || late < secs * 0.05) Brand.Emerald else if (late < 600 && late < secs * 0.2) Brand.Amber else Brand.Coral
    Column(
        modifier.fillMaxWidth().clip(shape).background(look.bar).border(1.dp, look.barLine, shape)
            .pointerInput(Unit) { detectVerticalDragGestures { _, dy -> if (dy < -6.dp.toPx()) open() } }
            .clickable(onClickLabel = "Trip options", onClick = onTrip).padding(room).padding(start = 12.dp, end = 12.dp, top = 6.dp, bottom = 8.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Box(Modifier.size(36.dp, 4.dp).background(look.quiet.copy(alpha = 0.5f), CircleShape))
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            val key = if (LocalDriveShow.current.calm && !low) 64.dp else 54.dp
            BarButton(Glyph.Search, "Add a stop", Brand.Cobalt, key, onSearch)
            Column(Modifier.weight(1f).padding(horizontal = 6.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                val left = if (mins < 60) "$mins min" else "${mins / 60} h ${"%02d".format(mins % 60)}"
                val there = "${arrivalText(secs)} · ${turnDistanceText(s?.remainingM ?: 0.0)}"
                if (low) BoxWithConstraints {
                    val k = shrinkToFit(maxWidth, 12.dp, listOf(left to TextStyle(fontSize = 24.sp, fontWeight = FontWeight.Bold), there to TextStyle(fontSize = 17.sp, fontWeight = FontWeight.SemiBold)))
                    Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                        Text(left, color = pace, fontSize = 24.sp * k, lineHeight = 28.sp, fontWeight = FontWeight.Bold, maxLines = 1, modifier = Modifier.alignByBaseline())
                        Text(there, color = look.ink, fontSize = 17.sp * k, lineHeight = 28.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, modifier = Modifier.alignByBaseline())
                    }
                } else {
                    OneLine(left, pace, 26, 28, FontWeight.Bold)
                    OneLine(there, look.ink, 17, 20, FontWeight.SemiBold)
                }
                if (s != null && !s.arrived && ui.stops.isNotEmpty() && s.toStopM >= 0) {
                    val stopMins = maxOf(1, (s.toStopS / 60).roundToInt())
                    Text("Next stop $stopMins min · ${ui.stops.first().name}", color = look.ink, fontSize = 13.sp, lineHeight = 15.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    return@Column
                }
                // No traffic key: say so, rather than a made-up delay (rule B4).
                val delay = ui.trafficDelayS
                if (delay == null) Text("Traffic unavailable", color = look.quiet, fontSize = 12.sp, lineHeight = 14.sp)
                else if (delay >= 60) Text("Traffic +${(delay / 60).roundToInt()} min", color = if (delay >= 300) Brand.Amber else look.quiet, fontSize = 12.sp, lineHeight = 14.sp)
            }
            BarButton(Glyph.Close, "End drive", Brand.Coral, key, onEnd)
        }
    }
}

@Composable
private fun BarButton(g: Glyph, description: String, color: Color, size: Dp, onClick: () -> Unit) {
    Box(
        Modifier.size(size).clip(CircleShape).background(color).clickable(onClick = onClick)
            .semantics { contentDescription = description },
        contentAlignment = Alignment.Center,
    ) { GlyphIcon(g, Color.White, 28.dp) }
}

/** Tapping the arrival bar: add a stop (A18), or end the drive with a confirm step. */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun TripSheet(
    destinationName: String, onEnd: () -> Unit, onDismiss: () -> Unit,
    startSearching: Boolean, startEnding: Boolean, searchStops: (String) -> List<Search.Result>, onAddStop: (Search.Result) -> String?,
    onBlock: (suspend (Double) -> String)?, onUnblock: (() -> Unit)?,
    stops: List<SavedPlace>, onStops: (List<SavedPlace>) -> String?, onBestOrder: suspend () -> String,
    report: Report, moving: Boolean, onHud: (() -> Unit)?, trip: Trip,
    /** The turns still to come, and how far along the way the car is. */ turns: List<Navigation.Step> = emptyList(), alongM: Double = 0.0,
    startReporting: Boolean = false,
) {
    // Typing is for a car that stands still, or for a passenger, who says so once a drive.
    var passenger by rememberSaveable { mutableStateOf(false) }
    // The magnifier: what is along the way first, which needs no typing. By name is one tap further.
    var onTheWay by remember { mutableStateOf(startSearching && trip.onTheWay != null) }
    val c = LocalDmColors.current
    var reporting by remember { mutableStateOf(startReporting) }
    var listing by remember { mutableStateOf(false) }
    var comparing by remember { mutableStateOf(false) }
    var quick by remember { mutableStateOf(false) }
    var blocking by remember { mutableStateOf(false) }
    var working by remember { mutableStateOf(false) }
    var outcome by remember { mutableStateOf<String?>(null) }
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var confirming by remember { mutableStateOf(startEnding) }
    var searching by remember { mutableStateOf(startSearching && trip.onTheWay == null) }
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
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp).padding(bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Text("Trip to $destinationName", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            if (searching) {
                // A18: add a stop. Search while driving is for the passenger; the stop is added when chosen.
                if (moving && !passenger) {
                    Text("Typing is for when you stand still.", color = c.text, fontSize = 16.sp)
                    Button(
                        onClick = { passenger = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text("I am a passenger", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                } else OutlinedTextField(
                    value = query, onValueChange = { query = it }, singleLine = true,
                    label = { Text("Add a stop") }, modifier = Modifier.fillMaxWidth(),
                )
                results.forEach { r ->
                    Button(
                        onClick = {
                            val error = onAddStop(r)
                            if (error == null) onDismiss() else problem = error
                        },
                        modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text("${r.name}${if (r.area.isBlank()) "" else ", ${r.area}"}", fontSize = 15.sp) }
                }
                if (query.isNotBlank() && results.isEmpty()) Text("No match", color = c.textMuted, fontSize = 14.sp)
                problem?.let { Text(it, color = c.text, fontSize = 14.sp, fontWeight = FontWeight.Bold) }
                Button(
                    onClick = { searching = false }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Back", fontSize = 15.sp) }
            } else if (onTheWay && trip.onTheWay != null) {
                Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState())) { OnTheWayList(trip.onTheWay, onDone = onDismiss) }
                Button(
                    onClick = { onTheWay = false; searching = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Search by name", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
            } else if (quick && trip.quick != null) {
                trip.quick.invoke()
            } else if (comparing) {
                Text("TomTom's map says something else here. After the drive you can say which is right.", color = c.textMuted, fontSize = 15.sp)
                Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                    for (a in trip.differs.filter { it.toM > alongM }) Column {
                        Text((if (a.fromM > alongM) "${distanceText(a.fromM - alongM)} · " else "Here · ") + a.what.road.ifBlank { "A road with no name" }, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
                        Text("TomTom: ${a.what.theirs}. Our map: ${a.what.ours}.", color = c.textMuted, fontSize = 15.sp)
                    }
                }
            } else if (listing) {
                Column(Modifier.heightIn(max = 460.dp).verticalScroll(rememberScrollState())) { TurnList(turns, alongM) }
            } else if (reporting) {
                ReportPage(report, moving)
            } else if (blocking && onBlock != null) {
                Text("How much of the road ahead is blocked?", color = c.text, fontSize = 16.sp)
                listOf("550 yards" to 503.0, "Half a mile" to 805.0, "1 mile" to 1609.0).forEach { (name, metres) ->
                    Button(
                        enabled = !working,
                        onClick = {
                            working = true
                            scope.launch {
                                val done = onBlock(metres)
                                working = false
                                if (done == "Going round") onDismiss() else outcome = done
                            }
                        },
                        modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                    ) { Text(name, fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                }
                if (working) Text("Looking for a way round…", color = c.textMuted, fontSize = 15.sp)
                outcome?.takeIf { it.isNotEmpty() }?.let { Text(it, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.Bold) }
            } else if (!confirming) {
                if (trip.onTheWay != null) Button(
                    onClick = { onTheWay = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Fuel, food and more on the way", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (turns.isNotEmpty()) Button(
                    onClick = { listing = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Every turn", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                val differ = trip.differs.count { it.toM > alongM }
                if (differ > 0) Button(
                    onClick = { comparing = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Where TomTom's map differs: $differ", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (trip.onShare != null) Button(
                    onClick = { trip.onShare.invoke(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Send my arrival time", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (trip.textsTo != null) Button(
                    onClick = { trip.onStopTexts(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Stop texting ${trip.textsTo}", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                else if (trip.onTexts != null && !moving) Button(
                    onClick = { trip.onTexts.invoke(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Keep somebody told by text", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (onBlock != null) Button(
                    onClick = { blocking = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Road ahead is blocked", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                Button(
                    onClick = { reporting = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Report something here", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (onHud != null) Button(
                    onClick = { onHud(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Speed and turn only", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (onUnblock != null) Button(
                    onClick = { onUnblock(); onDismiss() }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("The blocked road is open again", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                Button(
                    onClick = { searching = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Add a stop", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (trip.quick != null) Button(
                    onClick = { quick = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
                ) { Text("Quick settings", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
                if (stops.isNotEmpty()) StopList(stops, onStops, onBestOrder)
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

/** What else can be done about the trip. [onShare]: sends the arrival time, with no place in it. Null: not offered now. */
class Trip(
    val onTheWay: OnTheWay? = null, val onShare: (() -> Unit)? = null,
    /** Keeps somebody told by text messages: who is told now, picking somebody, and no more of it. */
    val textsTo: String? = null, val onTexts: (() -> Unit)? = null, val onStopTexts: () -> Unit = {},
    /** The few settings worth changing on the way. */
    val quick: (@Composable () -> Unit)? = null,
    /** Where TomTom's map and ours disagree on this route. */
    val differs: List<Navigation.Ahead> = emptyList(),
)

class Mic(val listening: Boolean, val tap: () -> Unit)

/** The dashcam, when it is on. [line]: what it has to say for a few seconds. */
class Dashcam(val filming: Boolean, val line: String?, val keep: () -> Unit)

/** What the driver can say about the road the car is on. Each gives back what was done, in words. */
class Report(val limit: (Int) -> String = { "" }, val undoLimit: () -> String = { "" }, val mark: (String) -> String = { "" }, /** Sends what was marked last to somebody the driver picks. */ val send: (() -> Unit)? = null,
    /** What is marked goes to other drivers too. */ val shared: Boolean = false,
    /** A direction was wrong: the last two minutes are kept. What it was, or "". */ val wrong: ((String) -> String)? = null)

/** One tap marks the place. The limit can be put right when standing still: it takes a look at the sign and a choice. */
@Composable
private fun ReportPage(report: Report, moving: Boolean) {
    val c = LocalDmColors.current
    var said by remember { mutableStateOf("") }
    var undo by remember { mutableStateOf(false) }
    @Composable fun key(label: String, onClick: () -> Unit) = Button(
        onClick = onClick, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
    ) { Text(label, fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
    if (report.wrong != null) {
        Text("DriveMate got it wrong", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        for (pair in listOf("Wrong turn", "Wrong lane", "Said too late", "Something else").chunked(2)) Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (kind in pair) Button(
                onClick = { said = report.wrong.invoke(kind); undo = false }, modifier = Modifier.weight(1f).heightIn(min = 60.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
            ) { Text(kind, fontSize = 16.sp, lineHeight = 19.sp, fontWeight = FontWeight.SemiBold, textAlign = androidx.compose.ui.text.style.TextAlign.Center) }
        }
        Text("Keeps the last two minutes on this phone, to look at later.", color = c.textMuted, fontSize = 14.sp)
        if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
        Text("Something on the road", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
    key("Mark this place") { said = report.mark("Marked on a drive"); undo = false }
    var marked by remember { mutableStateOf(false) }
    for (pair in listOf("Traffic", "Crash", "Police", "Blocked lane", "Bad weather", "Flood", "Pothole", "Something on the road", "Mobile speed camera", "Ice").chunked(2)) Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (kind in pair) Button(
            onClick = { said = report.mark(kind); undo = false; marked = said.startsWith("Marked") }, modifier = Modifier.weight(1f).heightIn(min = 60.dp),
            colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
        ) { Text(kind, fontSize = 16.sp, lineHeight = 19.sp, fontWeight = FontWeight.SemiBold, textAlign = androidx.compose.ui.text.style.TextAlign.Center) }
    }
    Text(if (report.shared) "Kept on this phone, and sent to other drivers without your name." else "Kept on this phone. Other drivers see it only if you send it to them.", color = c.textMuted, fontSize = 14.sp)
    if (marked && report.send != null) {
        if (moving) Text("Stopped, you can send it to somebody from here.", color = c.textMuted, fontSize = 14.sp)
        else key("Send it to somebody") { report.send.invoke() }
    }
    if (moving) Text("Stopped, you can put the speed limit right here.", color = c.textMuted, fontSize = 14.sp)
    else {
        Text("The speed limit here is", color = c.text, fontSize = 16.sp)
        FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            for (mph in listOf(10, 20, 30, 40, 50, 60, 70)) Box(
                Modifier.clip(CircleShape).clickable { said = report.limit(mph); undo = true }.semantics { contentDescription = "$mph miles an hour" },
            ) { LimitSign(mph, 60) }
        }
    }
    if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    if (undo && said.isNotEmpty()) key("Undo") { said = report.undoLimit(); undo = false }
}

/** The stops still to be made: earlier, later or out, and the quickest order. */
@Composable
private fun StopList(stops: List<SavedPlace>, onStops: (List<SavedPlace>) -> String?, onBestOrder: suspend () -> String) {
    val c = LocalDmColors.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var working by remember { mutableStateOf(false) }
    var said by remember { mutableStateOf("") }
    fun change(to: List<SavedPlace>) { said = onStops(to).orEmpty() }
    Text(if (stops.size == 1) "1 stop on the way" else "${stops.size} stops on the way", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.Bold)
    androidx.compose.foundation.lazy.LazyColumn(Modifier.fillMaxWidth().heightIn(max = 260.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        items(stops.size) { i ->
            val p = stops[i]
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                Text("${i + 1}  ${p.name}", color = c.text, fontSize = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
                if (i > 0) SmallKey("↑", "${p.name} earlier", !working) { change(stops.toMutableList().apply { add(i - 1, removeAt(i)) }) }
                if (i < stops.size - 1) SmallKey("↓", "${p.name} later", !working) { change(stops.toMutableList().apply { add(i + 1, removeAt(i)) }) }
                SmallKey("×", "Leave out ${p.name}", !working) { change(stops.filterIndexed { k, _ -> k != i }) }
            }
        }
    }
    if (stops.size > 1) Button(
        enabled = !working,
        onClick = { working = true; said = ""; scope.launch { said = onBestOrder(); working = false } }, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp),
        colors = ButtonDefaults.buttonColors(containerColor = c.surfaceLine, contentColor = c.text),
    ) { Text(if (working) "Working out the order…" else "Quickest order", fontSize = 17.sp, fontWeight = FontWeight.SemiBold) }
    if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp)
}

@Composable
private fun SmallKey(sign: String, description: String, enabled: Boolean, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(Modifier.size(52.dp).clip(CircleShape).background(c.surfaceLine).clickable(enabled = enabled, onClick = onClick).semantics { contentDescription = description },
        contentAlignment = Alignment.Center) { Text(sign, color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold) }
}

/** False when two arms leave in the same direction: a drawing could not tell them apart. */
private fun separateArms(step: Navigation.Step) = step.branches.sorted().zipWithNext().none { (a, b) -> b - a < 1.0 }

/**
 * Where to draw the arms of a fork: the way to take at its own angle, as on the road, and the others beside it on their
 * own side, never so close that they cannot be told apart. (Spreading them evenly made a straight road look like a bend.)
 */
internal fun forkAngles(step: Navigation.Step): List<Pair<Double, Boolean>> {
    val mine = step.branches.first()
    val at = step.arrowDeg
    val out = mutableListOf(at to true)
    for (side in listOf(-1, 1)) {
        var last = at
        for (arm in step.branches.drop(1).filter { (it - mine) * side > 0 }.sortedBy { (it - mine) * side }) {
            last = if (side > 0) maxOf(at + (arm - mine), last + 32.0) else minOf(at + (arm - mine), last - 32.0)
            out += last.coerceIn(-100.0, 100.0) to false
        }
    }
    return out
}

/** The real fork in place of a plain arrow: the way to take in white, the others faint. */
@Composable
private fun JunctionFork(step: Navigation.Step, color: Color) {
    val arms = forkAngles(step)
    Canvas(Modifier.size(72.dp).semantics { contentDescription = step.text }) {
        val w = size.width
        val fork = Offset(w / 2, w * 0.62f)
        for ((deg, chosen) in arms.asReversed()) {
            val angle = Math.toRadians(deg)
            val v = Offset(kotlin.math.sin(angle).toFloat(), -kotlin.math.cos(angle).toFloat())
            val tip = fork + v * (w * 0.5f)
            if (!chosen) {
                drawLine(Color(0xFF6F87A8), fork, fork + v * (w * 0.42f), w * 0.09f, StrokeCap.Round)
            } else {
                drawLine(color, Offset(fork.x, w * 0.95f), fork, w * 0.12f, StrokeCap.Round)
                drawLine(color, fork, fork + v * (w * 0.32f), w * 0.12f, StrokeCap.Round)
                arrowHead(tip, deg, color, w * 0.3f)
            }
        }
    }
}

/** [color]: how serious, as a dot; the words themselves stay dark on light or light on dark, to be read. */
@Composable
private fun StatusLine(text: String, color: Color) {
    val c = LocalDmColors.current
    Row(Modifier.background(c.surface, RoundedCornerShape(14.dp)).padding(horizontal = 14.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        if (color != c.text) Box(Modifier.size(10.dp).background(color, CircleShape))
        Text(text, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 4, overflow = TextOverflow.Ellipsis)
    }
}

/** How far, by the one formatter there is (dm::displayDistance): 2.4 mi, 0.5 mi, 0.1 mi, and yards below that; or km and m. */
internal fun turnDistanceText(metres: Double): String = distanceText(metres)
