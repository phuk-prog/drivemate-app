package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.runtime.withFrameNanos
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Navigation
import com.drivemate.app.engine.Planner
import com.drivemate.app.online.TrafficResult
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.theme.Brand
import com.drivemate.app.ui.theme.LocalDmColors
import kotlin.math.roundToInt
import kotlinx.coroutines.delay

/** Why you might pick this route, in a few words. */
fun reason(o: Planner.Option, all: List<Planner.Option>): String {
    val best = all.first()
    if (o.index == 0) return "Suggested"
    val shortest = all.minBy { it.metres }
    if (o == shortest && best.metres - o.metres > 1600) return "Shortest, ${distanceText(best.metres - o.metres)} less"
    if (best.motorwayM - o.motorwayM > 3000) return "Less motorway"
    if (o.motorwayM - best.motorwayM > 3000) return "More motorway"
    return "Another way"
}

/** Something routes can keep off, and whether they do now. */
class RouteChoice(val label: String, val on: Boolean, val toggle: () -> Unit)

/** The time of each route told the same way: with live traffic only when it is known for them all, so that one can be set against another. */
internal fun times(all: List<Planner.Option>, traffic: Map<Int, TrafficResult>): Map<Int, Double> =
    all.associate { o -> o.index to if (all.all { it.index in traffic }) o.secondsWith(traffic[o.index]?.delayS) else o.seconds }

/** "+2 min", "-3 min" or "Same time": another way against the one picked. */
internal fun differenceText(seconds: Double, than: Double): String {
    val m = (seconds / 60).roundToInt() - (than / 60).roundToInt()
    return if (m > 0) "+$m min" else if (m < 0) "$m min" else "Same time"
}

/** Where [route] is furthest from all of [others] (latitude, longitude): the place to name it on the map. Null: it never leaves them. */
internal fun apartAt(route: DoubleArray, others: List<DoubleArray>): DoubleArray? {
    fun some(r: DoubleArray): List<Pair<Double, Double>> { val n = r.size / 2; val step = maxOf(1, n / 200); return (0 until n step step).map { r[2 * it] to r[2 * it + 1] } }
    val rest = others.flatMap(::some)
    if (rest.isEmpty()) return null
    val best = some(route).maxByOrNull { p -> rest.minOf { near(p.first, p.second, it.first, it.second) } } ?: return null
    return doubleArrayOf(best.first, best.second).takeIf { rest.minOf { near(best.first, best.second, it.first, it.second) } > 80 }
}

/**
 * The route preview: the routes on the map, the picked one on a card, what to change about it, and Go. The other ways are bubbles on the
 * map; pulled up, the sheet lists them too, and every turn. Sideways the sheet sits on the left.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun PreviewScreen(
    /** Gets the boxes the cards cover, so no map label hides under them. */
    map: @Composable (Modifier, FloatArray) -> Unit,
    preview: RoutingController.Preview,
    startError: String?,
    onSelect: (Int) -> Unit,
    onGo: () -> Unit,
    onBack: () -> Unit,
    /** Said when the routes start from a rough position; empty when it is a good one. */
    fromWhere: String = "",
    /** How much the cards take at the top, the bottom and the left, as fractions of the screen: the routes are shown in the rest. */
    onRoom: (top: Float, bottom: Float, left: Float) -> Unit = { _, _, _ -> },
    /** Where places (lat, lon, ...) are on the map now, in pixels. Null: there is no map to put anything on. */
    placeOf: ((DoubleArray) -> FloatArray?)? = null,
    /** The map has been moved by hand, and the way back to the whole route. */
    moved: Boolean = false, onWhole: () -> Unit = {},
    /** The turns of the route picked. */
    turns: suspend () -> List<Navigation.Step> = { emptyList() },
    /** What routes can keep off, tolls first; each plans again at once. None: there is nothing planned to change. */
    choices: List<RouteChoice> = emptyList(),
    onAddStop: () -> Unit = {}, onRemoveStop: () -> Unit = {},
) {
    val c = LocalDmColors.current
    var top by remember { mutableStateOf(Rect.Zero) }
    var sheet by remember { mutableStateOf(Rect.Zero) }
    var size by remember { mutableStateOf(IntSize.Zero) }
    var full by rememberSaveable { mutableStateOf(false) }
    var options by rememberSaveable { mutableStateOf(false) }
    val wide = size.width > size.height
    val plan = preview.plan
    // Pulled up it covers most of the map: the routes stay where they were.
    LaunchedEffect(top, sheet, size, full, options) {
        if (size.height == 0 || sheet.height == 0f || full || options) return@LaunchedEffect
        if (wide) onRoom(top.bottom / size.height, 0f, sheet.right / size.width) else onRoom(top.bottom / size.height, (size.height - sheet.top) / size.height, 0f)
    }
    var steps by remember(plan, preview.selected) { mutableStateOf<List<Navigation.Step>?>(null) }
    LaunchedEffect(plan, preview.selected, full) { if (full && plan != null && steps == null) steps = turns() }

    val capsule: @Composable (Modifier) -> Unit = { m ->
        Row(
            m.onGloballyPositioned { top = it.boundsInRoot().copy(top = 0f) }.background(c.surface, RoundedCornerShape(28.dp)).border(1.dp, c.surfaceLine, RoundedCornerShape(28.dp)).padding(4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            IconSpot(Glyph.Back, "Back", onBack)
            Column(Modifier.weight(1f).padding(horizontal = 6.dp, vertical = 4.dp)) {
                Text(preview.to.name, color = c.text, fontSize = 18.sp, lineHeight = 22.sp, fontWeight = FontWeight.Bold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                    Box(Modifier.size(8.dp).background(if (fromWhere.isEmpty()) Brand.Emerald else Brand.Amber, CircleShape))
                    Text((if (fromWhere.isEmpty()) "Current location" else "About here") + if (preview.to.area.isEmpty()) "" else " → ${preview.to.area}",
                        color = c.textMuted, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
            }
            if (choices.isNotEmpty()) {
                Box(Modifier.size(1.dp, 32.dp).background(c.surfaceLine))
                IconSpot(Glyph.Gear, "Route options") { options = !options }
            }
        }
    }
    val docked: @Composable (Modifier) -> Unit = { m ->
        DockedSheet(m.onGloballyPositioned { sheet = it.boundsInRoot() }.then(sheetPull({ if (plan != null) full = true }, { if (options) options = false else full = false }))) {
            SheetHandle(if (full) "Hide the turns" else if ((plan?.options?.size ?: 0) > 1) "Show the turns and other ways" else "Show the turns") { full = !full && plan != null }
            Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                when {
                    preview.planning -> Text("Planning routes…", color = c.text, fontSize = 17.sp, modifier = Modifier.padding(8.dp))
                    plan == null -> Text(preview.error ?: "No route", color = c.alarm, fontSize = 17.sp, modifier = Modifier.padding(8.dp))
                    else -> {
                        plan.options.getOrNull(preview.selected)?.let { RouteCard(it, plan.options, preview.traffic) }
                        if (!full) plan.options.getOrNull(preview.selected)?.firstAction?.takeIf { it.isNotBlank() }?.let {
                            Text("At the start · $it", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                        }
                        for (w in preview.weather.orEmpty().take(3)) Text(w.text, color = c.caution, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                        if (fromWhere.isNotEmpty()) Text(fromWhere, color = c.textMuted, fontSize = 14.sp)
                        startError?.let { Text(it, color = c.alarm, fontSize = 14.sp) }
                    }
                }
                preview.stop?.let { StopRow(it, onRemoveStop) }
                if (options) for (x in choices) ChoiceRow(x)
                if (full && plan != null) {
                    val all = plan.options.filter { it.index != preview.selected }
                    if (all.isNotEmpty()) Text("Other ways", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                    for (o in all) OtherWay(o, plan.options, preview) { onSelect(o.index) }
                    Text("Every turn", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                    steps?.let { TurnList(it) } ?: Text("Reading the route…", color = c.text, fontSize = 15.sp)
                }
            }
            if (choices.isNotEmpty()) FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                ColourPill(Glyph.Gear, "Options", if (c.dark) c.route else Brand.Cobalt, c.route, Modifier.weight(1f)) { options = !options }
                ColourPill(Glyph.Plus, if (preview.stop == null) "Add stop" else "Change stop", Brand.Violet, c.violet, Modifier.weight(1f), onClick = onAddStop)
                choices.first().let { ColourPill(Glyph.Toll, it.label, Brand.Amber, c.caution, Modifier.weight(1f), on = it.on, onClick = it.toggle) }
            }
            if (plan != null && !preview.planning) Row(
                Modifier.fillMaxWidth().heightIn(min = 56.dp).clip(RoundedCornerShape(14.dp)).background(GO).clickable(onClick = onGo, role = Role.Button),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally),
            ) {
                // Dark on the green: white on it is under 3 to 1.
                Text("GO", color = Brand.Slate, fontSize = 20.sp, fontWeight = FontWeight.Black)
                GlyphIcon(Glyph.Chevron, Brand.Slate, 20.dp)
            }
        }
    }
    val whole: @Composable (Modifier) -> Unit = { m -> if (moved) RoundButton(Glyph.Route, "Whole route", 52.dp, m, onWhole) }

    BoxWithConstraints(Modifier.fillMaxSize().background(c.ground).onSizeChanged { size = it }) {
        map(Modifier.fillMaxSize(), listOf(top, sheet).flatMap { listOf(it.left, it.top, it.right, it.bottom) }.toFloatArray())
        if (plan != null && placeOf != null && !preview.planning) Bubbles(plan, preview, placeOf, top, sheet, wide, onSelect)
        val clear = WindowInsets.safeDrawing
        if (maxWidth > maxHeight) Row(Modifier.fillMaxSize()) {
            docked(Modifier.width(minOf(this@BoxWithConstraints.maxWidth * 0.46f, 440.dp)).align(Alignment.Bottom).heightIn(max = this@BoxWithConstraints.maxHeight * 0.96f))
            Column(Modifier.weight(1f).windowInsetsPadding(clear.only(WindowInsetsSides.Top + WindowInsetsSides.End)).padding(10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                capsule(Modifier.fillMaxWidth())
                whole(Modifier.align(Alignment.End))
            }
        } else Column(Modifier.fillMaxSize()) {
            Column(Modifier.weight(1f).windowInsetsPadding(clear.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal)).padding(horizontal = 12.dp, vertical = 10.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp)) {
                capsule(Modifier.fillMaxWidth())
                whole(Modifier.align(Alignment.End))
            }
            docked(Modifier.fillMaxWidth().heightIn(max = this@BoxWithConstraints.maxHeight * if (full || options) 0.82f else 0.68f))
        }
    }
}

private val GO = Brush.horizontalGradient(listOf(Brand.Emerald, Brand.EmeraldDeep))

@Composable
private fun IconSpot(g: Glyph, what: String, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(Modifier.size(48.dp).clip(CircleShape).clickable(onClick = onClick).semantics { contentDescription = what }, contentAlignment = Alignment.Center) { GlyphIcon(g, c.text) }
}

/** The other ways, named on the map where they are furthest from the one picked: "+2 min", and a tap picks it. */
@Composable
private fun Bubbles(plan: Planner, preview: RoutingController.Preview, placeOf: (DoubleArray) -> FloatArray?, top: Rect, sheet: Rect, wide: Boolean, onSelect: (Int) -> Unit) {
    val c = LocalDmColors.current
    val ways = remember(plan, preview.selected) {
        plan.options.filter { it.index != preview.selected }.mapNotNull { o -> apartAt(o.points, plan.options.filter { it.index != o.index }.map { it.points })?.let { o to it } }
    }
    if (ways.isEmpty()) return
    var at by remember(ways) { mutableStateOf<List<Float>>(emptyList()) }
    LaunchedEffect(ways, placeOf) {
        val where = ways.flatMap { it.second.toList() }.toDoubleArray()
        while (true) {
            val now = placeOf(where)?.toList().orEmpty()
            // With every picture while the map moves; now and then when it stands still.
            if (now != at) { at = now; withFrameNanos {} } else delay(120)
        }
    }
    val secs = times(plan.options, preview.traffic)
    val than = secs[preview.selected] ?: return
    Layout({
        for ((o, _) in ways) {
            val text = differenceText(secs.getValue(o.index), than)
            Box(Modifier.heightIn(min = 48.dp).clip(RoundedCornerShape(12.dp)).clickable { onSelect(o.index) }
                .semantics { contentDescription = "Another way, $text, ${distanceText(o.metres)}" + (if (o.via.isEmpty()) "" else ", via ${o.via.joinToString(", ")}") + if (o.closed) ", road closed" else "" },
                contentAlignment = Alignment.Center) {
                Text(text, color = if (o.closed) c.alarm else c.violet, fontSize = 15.sp, fontWeight = FontWeight.Bold, maxLines = 1,
                    modifier = Modifier.background(c.surface, RoundedCornerShape(12.dp)).border(1.5.dp, Brand.Violet, RoundedCornerShape(12.dp)).padding(horizontal = 12.dp, vertical = 7.dp))
            }
        }
    }, Modifier.fillMaxSize()) { all, room ->
        val done = mutableListOf<Rect>()
        val boxes = all.map { it.measure(room.copy(minWidth = 0, minHeight = 0)) }
        layout(room.maxWidth, room.maxHeight) {
            if (at.size == 2 * boxes.size) boxes.forEachIndexed { i, b ->
                val x = at[2 * i] - b.width / 2f
                val y = at[2 * i + 1] - b.height / 2f
                val r = Rect(x, y, x + b.width, y + b.height)
                val free = !x.isNaN() && !y.isNaN() && r.left >= (if (wide) sheet.right else 0f) && r.right <= room.maxWidth && r.top >= top.bottom && r.bottom <= (if (wide) room.maxHeight.toFloat() else sheet.top)
                // Under a card or on another one it is left out: the sheet lists them all.
                if (free && done.none { it.overlaps(r) }) { done += r; b.place(x.roundToInt(), y.roundToInt()) }
            }
        }
    }
}

/** What is known about the route picked. "Fastest" only when live traffic is known for them all. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun RouteCard(o: Planner.Option, all: List<Planner.Option>, traffic: Map<Int, TrafficResult>) {
    val c = LocalDmColors.current
    val delayS = traffic[o.index]?.delayS
    val secs = times(all, traffic)
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).border(2.dp, if (c.dark) c.route else Brand.Cobalt, RoundedCornerShape(14.dp)).padding(horizontal = 14.dp, vertical = 10.dp),
        verticalArrangement = Arrangement.spacedBy(3.dp),
    ) {
        FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(4.dp), modifier = Modifier.fillMaxWidth()) {
            if (o.closed) Badge("Road closed on this way", Brand.Coral, c.alarm)
            else Badge(if (all.size > 1 && all.all { it.index in traffic } && all.none { !it.closed && secs.getValue(it.index) < secs.getValue(o.index) }) "Fastest now" else reason(o, all), Brand.Emerald, c.ok)
            if (delayS != null) if (delayS >= 60) Badge("Traffic +${(delayS / 60).roundToInt()} min", Brand.Amber, c.caution) else Badge("Delay under 1 min", Brand.Emerald, c.ok)
            if (o.toll && o.charges.isEmpty()) Badge("Toll", Brand.Amber, c.caution)
            if (o.ferry) Badge("Ferry", Brand.Cobalt, c.route)
        }
        Row(verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Text(durationText(o.secondsWith(delayS)), color = c.text, fontSize = 28.sp, lineHeight = 32.sp, fontWeight = FontWeight.Bold, modifier = Modifier.weight(1f))
            Text("Arrive", color = c.textMuted, fontSize = 14.sp, modifier = Modifier.padding(bottom = 3.dp))
            Text(arrivalText(o.secondsWith(delayS)), color = c.text, fontSize = 20.sp, lineHeight = 28.sp, fontWeight = FontWeight.Bold)
        }
        Text(distanceText(o.metres) + if (o.via.isEmpty()) "" else " · via ${o.via.joinToString(", ")}", color = c.textMuted, fontSize = 15.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
        val over = o.limits.filter { !it.endsThere }
        for (l in over.take(2)) Text(l.text + " on this way", color = c.alarm, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
        if (over.isEmpty()) o.limits.firstOrNull()?.let { Text(it.text, color = c.textMuted, fontSize = 14.sp) }
        for (x in o.charges) Text(x.text, color = if (x.banned) c.alarm else c.caution, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
    }
}

@Composable
private fun Badge(text: String, tint: Color, ink: Color) =
    Text(text, color = ink, fontSize = 14.sp, fontWeight = FontWeight.Bold, modifier = Modifier.background(tint.copy(alpha = 0.1f), CircleShape).padding(horizontal = 10.dp, vertical = 3.dp))

@Composable
private fun OtherWay(o: Planner.Option, all: List<Planner.Option>, preview: RoutingController.Preview, onClick: () -> Unit) {
    val c = LocalDmColors.current
    val secs = times(all, preview.traffic)
    Row(
        Modifier.fillMaxWidth().heightIn(min = 56.dp).clip(RoundedCornerShape(14.dp)).background(c.surface).border(1.5.dp, c.surfaceLine, RoundedCornerShape(14.dp)).clickable(onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(Modifier.weight(1f)) {
            Text(durationText(secs.getValue(o.index)) + " · " + distanceText(o.metres), color = c.text, fontSize = 17.sp, fontWeight = FontWeight.Bold)
            Text(listOfNotNull(if (o.closed) "Road closed on this way" else reason(o, all), o.via.takeIf { it.isNotEmpty() }?.let { "via ${it.joinToString(", ")}" }, "Toll".takeIf { o.toll }, "Ferry".takeIf { o.ferry }).joinToString(" · "),
                color = if (o.closed) c.alarm else c.textMuted, fontSize = 14.sp)
            for (l in o.limits.filter { !it.endsThere }.take(1)) Text(l.text + " on this way", color = c.alarm, fontSize = 14.sp)
            for (x in o.charges) Text(x.text, color = if (x.banned) c.alarm else c.caution, fontSize = 14.sp)
        }
        Text(differenceText(secs.getValue(o.index), secs.getValue(preview.selected)), color = c.violet, fontSize = 16.sp, fontWeight = FontWeight.Bold)
    }
}

@Composable
private fun StopRow(p: SavedPlace, onRemove: () -> Unit) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).border(1.5.dp, Brand.Violet, RoundedCornerShape(14.dp)).padding(start = 14.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
        GlyphIcon(Glyph.Pin, c.violet, 22.dp)
        Text("By way of ${p.name}", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
        IconSpot(Glyph.Close, "Remove the stop", onRemove)
    }
}

@Composable
private fun ChoiceRow(x: RouteChoice) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(x.on, role = Role.Switch) { x.toggle() }.padding(horizontal = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(x.label, color = c.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
        DmSwitch(x.on, null)
    }
}

/** Every turn, with how far along the way it is. */
@Composable
private fun TurnList(steps: List<Navigation.Step>) {
    val c = LocalDmColors.current
    for (s in steps) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        ManeuverIcon(s.type, s.turnDeg, c.text, 30.dp, "", s.ringArmsDeg, s.ringExitDeg)
        Text(s.text, color = c.text, fontSize = 15.sp, modifier = Modifier.weight(1f))
        if (s.atM > 0) Text(turnDistanceText(s.atM), color = c.textMuted, fontSize = 14.sp)
    }
}
