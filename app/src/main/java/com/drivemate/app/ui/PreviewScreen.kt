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
import androidx.compose.foundation.layout.widthIn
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
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.zIndex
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
import kotlinx.coroutines.launch

/** Why you might pick this route, in a few words. */
fun reason(o: Planner.Option, all: List<Planner.Option>): String {
    val best = all.first()
    if (o.goal == com.drivemate.app.data.RouteGoal.Shortest) return "The shortest"
    if (o.goal == com.drivemate.app.data.RouteGoal.LeastFuel) return "Least fuel, an estimate"
    if (o.goal == com.drivemate.app.data.RouteGoal.Scenic) return "Scenic: quieter, winding roads"
    if (o.index == 0) return "Suggested"
    val shortest = all.minBy { it.metres }
    if (o == shortest && best.metres - o.metres > 1600) return "Shortest, ${distanceText(best.metres - o.metres)} less"
    if (best.motorwayM - o.motorwayM > 3000) return "Less motorway"
    if (o.motorwayM - best.motorwayM > 3000) return "More motorway"
    return "Another way"
}

/** What routes are chosen for, and how to change it. */
class GoalChoice(val now: com.drivemate.app.data.RouteGoal, val pick: (com.drivemate.app.data.RouteGoal) -> Unit)

/** Where to charge. [plan]: works it out, null when it cannot; [use]: puts its stops on the way; [used]: the plan whose stops are on it now. */
class ChargeWays(val plan: suspend () -> com.drivemate.app.engine.Charging.Plan?, val use: (com.drivemate.app.engine.Charging.Plan) -> Unit, val used: com.drivemate.app.engine.Charging.Plan? = null)

/** Where the route starts, and what can be kept of it. [start]: its name when that is not where the car is. */
class TripKeeping(
    val start: String?, val onStart: () -> Unit, val onSwap: () -> Unit, val onHere: () -> Unit, val onSave: () -> String, val onShare: () -> Unit,
    /** Keeps the drive for a day and a time, to be there (true) or to leave (false); what came of it, in words. */
    val plan: suspend (java.time.LocalDate, java.time.LocalTime, Boolean) -> String,
)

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
    onAddStop: () -> Unit = {},
    /** The stops in another order, or fewer of them: planned again at once. */
    onStops: (List<SavedPlace>) -> Unit = {},
    /** The stops in the quickest order; what came of it, in words. */
    onBestOrder: suspend () -> String = { "" },
    /** Fuel, food and the like along the way picked. Null: not to be had. */
    onTheWay: OnTheWay? = null,
    onParkingThere: (() -> Unit)? = null,
    /** When to set off to be there at a time, in words. */
    leaveBy: (suspend (java.time.LocalTime) -> String)? = null,
    /** When one would be there, setting off at a time, in words. */
    arriveIf: (suspend (java.time.LocalTime) -> String)? = null,
    /** Whether the place is a favourite, and how to change that. Null: there is no place yet. */
    favourite: Pair<Boolean, () -> Unit>? = null,
    /** An electric car's range, as its driver gave it; null for any other vehicle. */
    range: com.drivemate.app.data.EvRange? = null,
    goal: GoalChoice? = null,
    /** Another of the ways in at the place. */
    onWayIn: (Int) -> Unit = {},
    /** For an electric car that has to charge on the way. */
    charging: ChargeWays? = null,
    keeping: TripKeeping? = null,
    /** What to see to before setting off ([com.drivemate.app.data.Ready]). */
    ready: List<com.drivemate.app.data.Ready.Item> = emptyList(),
    /** About what a way costs, in words; null: not known. */
    costOf: (Planner.Option) -> String? = { null },
    /** The fuel of a way in pounds, to set one against another; null: not known. */
    fuelOf: (Planner.Option) -> Double? = { null },
    /** Detailed maps that this way needs and the phone lacks: what to say, and fetching them, which says what came of it. */
    detail: Pair<String, () -> String>? = null,
) {
    val c = LocalDmColors.current
    var top by remember { mutableStateOf(Rect.Zero) }
    var sheet by remember { mutableStateOf(Rect.Zero) }
    var size by remember { mutableStateOf(IntSize.Zero) }
    var full by rememberSaveable { mutableStateOf(false) }
    var options by rememberSaveable { mutableStateOf(false) }
    var along by rememberSaveable { mutableStateOf(false) }
    val picked = preview.plan?.options?.getOrNull(preview.selected)
    val charged = charging?.used
    val reach = if (picked == null || range == null || charged != null) null else rangeWords(range, picked.metres, System.currentTimeMillis())
    val wide = size.width > size.height
    val plan = preview.plan
    // Pulled up it covers most of the map: the routes stay where they were.
    LaunchedEffect(top, sheet, size, full, options, along) {
        if (size.height == 0 || sheet.height == 0f || full || options || along) return@LaunchedEffect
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
                    Box(Modifier.size(8.dp).background(if (fromWhere.isEmpty() || keeping?.start != null) Brand.Emerald else Brand.Amber, CircleShape))
                    Text((if (keeping?.start != null) keeping.start else if (fromWhere.isEmpty()) "Current location" else "About here") + if (preview.to.area.isEmpty()) "" else " → ${preview.to.area}",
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
        DockedSheet(m.onGloballyPositioned { sheet = it.boundsInRoot() }.then(sheetPull({ if (plan != null) full = true }, { if (options) options = false else if (along) along = false else full = false }))) {
            SheetHandle(if (full) "Hide the turns" else if ((plan?.options?.size ?: 0) > 1) "Show the turns and other ways" else "Show the turns") { full = !full && plan != null }
            Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                when {
                    preview.planning -> Text("Planning routes…", color = c.text, fontSize = 17.sp, modifier = Modifier.padding(8.dp))
                    plan == null -> Text(preview.error ?: "No route", color = c.alarm, fontSize = 17.sp, modifier = Modifier.padding(8.dp))
                    else -> {
                        plan.options.getOrNull(preview.selected)?.let { RouteCard(it, plan.options, preview.traffic, costOf(it)) }
                        if (!full) plan.options.getOrNull(preview.selected)?.firstAction?.takeIf { it.isNotBlank() }?.let {
                            Text("At the start · $it", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                        }
                        preview.ends.takeIf { it.startM >= 25 && keeping?.start == null }?.let {
                            Text("The road begins ${turnDistanceText(it.startM)} ${windOf(it.startDeg)} of you. The dots on the map point straight to it.", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                        }
                        // One card with what needs doing, the weightiest first; none when there is nothing to do.
                        val see = ready + listOfNotNull(reach?.takeIf { it.short }?.let { com.drivemate.app.data.Ready.Item(it.text, 1) })
                        if (see.isNotEmpty()) ReadyCard(see.sortedBy { it.weight })
                        if (keeping?.start != null) Text("Starts at ${keeping.start}, not where you are.", color = c.caution, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                        else if (fromWhere.isNotEmpty()) Text(fromWhere, color = c.textMuted, fontSize = 14.sp)
                        reach?.takeIf { !it.short }?.let { Text(it.text, color = c.textMuted, fontSize = 15.sp) }
                        if (goal != null && goal.now != com.drivemate.app.data.RouteGoal.Quickest && plan.options.none { it.goal == goal.now })
                            Text(when (goal.now) {
                                com.drivemate.app.data.RouteGoal.Shortest -> "No shorter way that is worth it was found. This is the quickest."
                                com.drivemate.app.data.RouteGoal.Scenic -> "No scenic way that is worth it was found. This is the quickest."
                                else -> "No way that takes less fuel was found. This is the quickest."
                            }, color = c.textMuted, fontSize = 14.sp)
                        startError?.let { Text(it, color = c.alarm, fontSize = 14.sp) }
                        if (detail != null) {
                            var got by remember(detail.first) { mutableStateOf("") }
                            Text(got.ifEmpty { detail.first }, color = c.textMuted, fontSize = 15.sp)
                            if (got.isEmpty()) TextLine(Glyph.Layers, "Get them on Wi-Fi") { got = detail.second() }
                        }
                    }
                }
                if (charging != null && plan != null && (charged != null || (reach?.short == true && preview.stops.isEmpty()))) ChargeStops(charging, plan)
                if (preview.waysIn.size > 1) WaysIn(preview, onWayIn)
                if (preview.stops.isNotEmpty()) Stops(preview.stops, preview.planning, onStops, onBestOrder)
                if (options) {
                    Text("For this trip only. Settings has the usual ones.", color = c.textMuted, fontSize = 14.sp)
                    if (goal != null) Column {
                        Text("Choose the way by", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                        Choice(com.drivemate.app.data.RouteGoal.entries.map { it to it.label }, goal.now, onPick = goal.pick)
                    }
                    for (x in choices) ChoiceRow(x)
                    if (plan != null && leaveBy != null) AtTime("I want to be there at…", "Be there at", leaveBy, preview)
                    if (plan != null && arriveIf != null) AtTime("I want to leave at…", "Leave at", arriveIf, preview)
                    if (keeping != null) {
                        TextLine(Glyph.Pin, if (keeping.start == null) "Start from another place" else "Start from a different place", keeping.onStart)
                        if (keeping.start != null) TextLine(Glyph.Recentre, "Start from where I am", keeping.onHere)
                        TextLine(Glyph.Route, "Swap start and end", keeping.onSwap)
                        if (plan != null) {
                            var kept by remember(preview.to, preview.stops) { mutableStateOf("") }
                            TextLine(Glyph.Star, "Save this route") { kept = keeping.onSave() }
                            if (kept.isNotEmpty()) Text(kept, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
                            TextLine(Glyph.Next, "Send this route to somebody", keeping.onShare)
                            PlanLater(keeping)
                        }
                    }
                    if (favourite != null) TextLine(Glyph.Star, if (favourite.first) "Take ${preview.to.name} out of favourites" else "Keep ${preview.to.name} as a favourite", favourite.second)
                    if (onParkingThere != null) TextLine(Glyph.Parking, "Parking near ${preview.to.name}", onParkingThere)
                }
                if (along && plan != null && onTheWay != null) OnTheWayList(onTheWay, if (reach?.short == true) com.drivemate.app.online.NearbyKind.Charging else com.drivemate.app.online.NearbyKind.Fuel,
                    if (reach?.short == true) range!!.usableM() else Double.MAX_VALUE) { along = false }
                if (full && plan != null) {
                    val all = plan.options.filter { it.index != preview.selected }
                    if (all.isNotEmpty()) Text("Other ways", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                    for (o in all) OtherWay(o, plan.options, preview, fuelOf(o)) { onSelect(o.index) }
                    Text("Every turn", color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.Bold)
                    steps?.let { TurnList(it) } ?: Text("Reading the route…", color = c.text, fontSize = 15.sp)
                }
            }
            if (choices.isNotEmpty()) FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                ColourPill(Glyph.Gear, "Options", if (c.dark) c.route else Brand.Cobalt, c.route, Modifier.weight(1f)) { options = !options }
                if (onTheWay != null && plan != null) ColourPill(Glyph.Fuel, if (reach?.short == true) "Charge" else "On the way", if (reach?.short == true) Brand.Amber else Brand.Violet, if (reach?.short == true) c.caution else c.violet, Modifier.weight(1f)) { along = !along; options = false }
                ColourPill(Glyph.Plus, "Add stop", Brand.Violet, c.violet, Modifier.weight(1f), onClick = onAddStop)
                choices.first().let { ColourPill(Glyph.Toll, it.label, Brand.Amber, c.caution, Modifier.weight(1f), on = it.on, onClick = it.toggle) }
            }
            // Only for a way that is there and is the one asked for: greyed out until then.
            val ready = picked != null && !preview.planning
            if (ready || preview.planning) Row(
                Modifier.fillMaxWidth().heightIn(min = 56.dp).clip(RoundedCornerShape(14.dp)).then(if (ready) Modifier.background(GO) else Modifier.background(c.surfaceLine)).clickable(enabled = ready, onClick = onGo, role = Role.Button),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally),
            ) {
                // Dark on the green: white on it is under 3 to 1.
                Text(if (keeping?.start != null) "PLAN FROM WHERE I AM" else "GO", color = if (ready) Brand.Slate else c.textMuted, fontSize = 20.sp, fontWeight = FontWeight.Black)
                GlyphIcon(Glyph.Chevron, if (ready) Brand.Slate else c.textMuted, 20.dp)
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
            docked(Modifier.fillMaxWidth().heightIn(max = this@BoxWithConstraints.maxHeight * if (full || options || along) 0.82f else 0.68f))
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
private fun RouteCard(o: Planner.Option, all: List<Planner.Option>, traffic: Map<Int, TrafficResult>, cost: String?) {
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
        cost?.let { Text(it, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold) }
        onTheRoute(o.cameras, o.humps, o.lights, o.hard)?.let { Text(it, color = c.textMuted, fontSize = 15.sp) }
        val over = o.limits.filter { !it.endsThere }
        if (over.isEmpty()) o.limits.firstOrNull()?.let { Text(it.text, color = c.textMuted, fontSize = 14.sp) }
    }
}

/** "Before you go": what to see to, each with a mark for how much it matters. */
@Composable
internal fun ReadyCard(items: List<com.drivemate.app.data.Ready.Item>) {
    val c = LocalDmColors.current
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).border(1.5.dp, if (items.first().weight == 0) c.alarm else c.surfaceLine, RoundedCornerShape(14.dp)).padding(horizontal = 14.dp, vertical = 10.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Text("Before you go", color = c.text, fontSize = 17.sp, fontWeight = FontWeight.Bold)
        for (x in items.take(5)) Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            // A shape as well as a colour.
            Text(if (x.weight == 0) "!" else if (x.weight == 1) "\u25CF" else "\u25CB", color = if (x.weight == 0) c.alarm else if (x.weight == 1) c.caution else c.textMuted, fontSize = 15.sp, lineHeight = 20.sp, fontWeight = FontWeight.Bold, modifier = Modifier.widthIn(min = 14.dp))
            Text(x.text, color = c.text, fontSize = 15.sp, lineHeight = 20.sp, fontWeight = if (x.weight < 2) FontWeight.SemiBold else FontWeight.Normal)
        }
    }
}

/** What is on a route, in short: "4 cameras · 2 bumps · 6 lights"; null when there is nothing to say. */
internal fun onTheRoute(cameras: Int, humps: Int, lights: Int, hard: Int = 0): String? =
    listOf(cameras to "camera", humps to "bump", lights to "light", hard to "difficult junction").filter { it.first > 0 }.joinToString(" · ") { (n, what) -> "$n $what${if (n == 1) "" else "s"}" }.ifEmpty { null }

@Composable
private fun Badge(text: String, tint: Color, ink: Color) =
    Text(text, color = ink, fontSize = 14.sp, fontWeight = FontWeight.Bold, modifier = Modifier.background(tint.copy(alpha = 0.1f), CircleShape).padding(horizontal = 10.dp, vertical = 3.dp))

@Composable
private fun OtherWay(o: Planner.Option, all: List<Planner.Option>, preview: RoutingController.Preview, fuel: Double?, onClick: () -> Unit) {
    val c = LocalDmColors.current
    val secs = times(all, preview.traffic)
    Row(
        Modifier.fillMaxWidth().heightIn(min = 56.dp).clip(RoundedCornerShape(14.dp)).background(c.surface).border(1.5.dp, c.surfaceLine, RoundedCornerShape(14.dp)).clickable(onClick = onClick)
            .padding(horizontal = 14.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Column(Modifier.weight(1f)) {
            Text(durationText(secs.getValue(o.index)) + " · " + distanceText(o.metres), color = c.text, fontSize = 17.sp, fontWeight = FontWeight.Bold)
            Text(listOfNotNull(if (o.closed) "Road closed on this way" else reason(o, all), o.via.takeIf { it.isNotEmpty() }?.let { "via ${it.joinToString(", ")}" }, "Toll".takeIf { o.toll }, "Ferry".takeIf { o.ferry }, fuel?.let { "fuel about ${com.drivemate.app.data.JourneyCost.pounds(it)}" }).joinToString(" · "),
                color = if (o.closed) c.alarm else c.textMuted, fontSize = 14.sp)
            for (l in o.limits.filter { !it.endsThere }.take(1)) Text(l.text + " on this way", color = c.alarm, fontSize = 14.sp)
            for (x in o.charges) Text(x.text, color = if (x.banned) c.alarm else c.caution, fontSize = 14.sp)
        }
        Text(differenceText(secs.getValue(o.index), secs.getValue(preview.selected)), color = c.violet, fontSize = 16.sp, fontWeight = FontWeight.Bold)
    }
}

/** The stops on the way, in order: earlier, later or out, and all of them in the quickest order. */
@Composable
private fun Stops(stops: List<SavedPlace>, planning: Boolean, onStops: (List<SavedPlace>) -> Unit, onBestOrder: suspend () -> String) {
    val c = LocalDmColors.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var said by remember(stops) { mutableStateOf("") }
    var working by remember(stops) { mutableStateOf(false) }
    Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
        var held by remember(stops) { mutableStateOf(-1) }
        var by by remember(stops) { mutableStateOf(0f) }
        var high by remember(stops) { mutableStateOf(1) }
        stops.forEachIndexed { i, p ->
            Row(Modifier.zIndex(if (held == i) 1f else 0f).graphicsLayer { translationY = if (held == i) by else 0f }.onSizeChanged { high = it.height }.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).border(1.5.dp, Brand.Violet, RoundedCornerShape(14.dp)).padding(start = 14.dp), verticalAlignment = Alignment.CenterVertically) {
                // The number is the handle: hold it and drag. The arrows do the same for those who cannot.
                Text("${i + 1}" + if (stops.size > 1) " \u2261" else "", color = c.violet, fontSize = 17.sp, fontWeight = FontWeight.Bold, modifier = if (stops.size < 2 || planning) Modifier else Modifier.padding(vertical = 12.dp).pointerInput(stops) {
                    detectDragGestures(
                        onDragStart = { held = i; by = 0f }, onDragCancel = { held = -1 },
                        onDragEnd = {
                            val to = (i + (by / (high + 6.dp.toPx())).roundToInt()).coerceIn(0, stops.size - 1)
                            held = -1
                            if (to != i) onStops(stops.toMutableList().apply { add(to, removeAt(i)) })
                        },
                    ) { change, d -> change.consume(); by += d.y }
                })
                Text(p.name, color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f).padding(horizontal = 10.dp))
                if (i > 0) Sign("\u2191", "${p.name} earlier", !planning) { onStops(stops.toMutableList().apply { add(i - 1, removeAt(i)) }) }
                if (i < stops.size - 1) Sign("\u2193", "${p.name} later", !planning) { onStops(stops.toMutableList().apply { add(i + 1, removeAt(i)) }) }
                IconSpot(Glyph.Close, "Remove the stop ${p.name}") { onStops(stops.filterIndexed { k, _ -> k != i }) }
            }
        }
        if (stops.size > 1) TextLine(Glyph.Route, if (working) "Working out the order…" else "Quickest order") { if (!working && !planning) { working = true; scope.launch { said = onBestOrder(); working = false } } }
        if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp)
    }
}

@Composable
private fun Sign(sign: String, what: String, enabled: Boolean, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Box(Modifier.size(48.dp).clip(CircleShape).clickable(enabled = enabled, onClick = onClick).semantics { contentDescription = what }, contentAlignment = Alignment.Center) {
        Text(sign, color = if (enabled) c.text else c.textMuted, fontSize = 20.sp, fontWeight = FontWeight.Bold)
    }
}

@Composable
private fun TextLine(g: Glyph, text: String, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clip(RoundedCornerShape(12.dp)).clickable(role = Role.Button, onClick = onClick).padding(horizontal = 6.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        GlyphIcon(g, c.route, 22.dp)
        Text(text, color = c.route, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
    }
}

/** "north", "south-west". */
internal fun windOf(deg: Double) = listOf("north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west")[Math.floorMod(Math.round(deg / 45).toInt(), 8)]

/** Which door to go to, where the map knows more than the middle of the place. */
@Composable
private fun WaysIn(preview: RoutingController.Preview, onPick: (Int) -> Unit) {
    val c = LocalDmColors.current
    var open by remember(preview.to) { mutableStateOf(false) }
    val now = preview.waysIn.getOrNull(preview.wayIn) ?: return
    // Of several of one kind each gets a number.
    fun name(i: Int): String {
        val w = preview.waysIn[i]
        val same = preview.waysIn.indices.filter { preview.waysIn[it].kind == w.kind }
        return w.kind.label + (if (same.size > 1) " ${same.indexOf(i) + 1}" else "") + if (w.note.isBlank()) "" else ", ${w.note}"
    }
    TextLine(Glyph.Pin, "To: ${name(preview.wayIn).replaceFirstChar { it.lowercase() }}" + if (open) "" else ". Change") { open = !open }
    if (open) {
        Choice(preview.waysIn.indices.map { it to name(it) }, preview.wayIn, enabled = { !preview.planning }) { open = false; if (it != preview.wayIn) onPick(it) }
        Text("From OpenStreetMap" + (if (now.kind == RoutingController.WayIn.Kind.LastTime || preview.waysIn.any { it.kind == RoutingController.WayIn.Kind.LastTime }) " and your own last visit" else "") + ". Go by the signs there.", color = c.textMuted, fontSize = 13.sp)
    }
}

/** Where to charge, for how long, and what is left each time. All of it an estimate, and said so. */
@Composable
private fun ChargeStops(w: ChargeWays, planner: Planner) {
    val c = LocalDmColors.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var found by remember(planner) { mutableStateOf(w.used) }
    var working by remember(planner) { mutableStateOf(false) }
    var none by remember(planner) { mutableStateOf(false) }
    val p = found
    if (p == null) {
        TextLine(Glyph.Charging, if (working) "Working out where to charge…" else "Plan the charging stops") { if (!working) { working = true; scope.launch { found = w.plan(); none = found == null; working = false } } }
        if (none) Text("It could not be worked out from here.", color = c.textMuted, fontSize = 15.sp)
        return
    }
    if (p.state == com.drivemate.app.engine.Charging.State.NoWay) return Text("No plan found that keeps your reserve, with chargers whose plug and power the map knows. Look for one yourself before you set off.", color = c.alarm, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    if (p.state == com.drivemate.app.engine.Charging.State.NotNeeded) return Text("With hills and speed counted you may just make it, with about ${p.endPct}% left. An estimate.", color = c.text, fontSize = 15.sp)
    Column(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).border(1.5.dp, Brand.Amber, RoundedCornerShape(14.dp)).padding(14.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        for (s in p.stops) Column {
            Text("${s.place.name} \u00B7 ${s.minutes} min", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
            Text("${s.kw} kW. Arrive with about ${s.arrivePct}%, charge to ${s.leavePct}%" + (if (s.cars > 1) ". Room for ${s.cars}" else "") + (if (s.seen.isBlank()) "" else ". Last checked for the map ${s.seen}"), color = c.textMuted, fontSize = 14.sp)
            Text(s.spare?.let { "If it does not work: ${it.name}, close by" } ?: "No other one close by that the map knows of", color = if (s.spare == null) c.caution else c.textMuted, fontSize = 14.sp)
        }
        Text("About ${(p.chargeS / 60).roundToInt()} min for charging, on top of the driving time. About ${p.endPct}% left at the end.", color = c.text, fontSize = 15.sp)
        Text("An estimate from your figures. The map does not know whether a charger works or is free: check before you count on it.", color = c.textMuted, fontSize = 13.sp)
        if (w.used == null) TextLine(Glyph.Plus, if (p.stops.size == 1) "Add this stop" else "Add these ${p.stops.size} stops") { w.use(p) }
    }
}

/** "I want to be there at", "I want to leave at": the driver picks a time and [work] says what comes of it, by the usual traffic then. */
@Composable
private fun AtTime(ask: String, set: String, work: suspend (java.time.LocalTime) -> String, preview: RoutingController.Preview) {
    val c = LocalDmColors.current
    val context = androidx.compose.ui.platform.LocalContext.current
    var at by remember { mutableStateOf<java.time.LocalTime?>(null) }
    var said by remember { mutableStateOf("") }
    LaunchedEffect(at, preview.plan, preview.stops) { at?.let { said = "Working it out…"; said = work(it) } }
    TextLine(Glyph.Clock, at?.let { "$set %02d:%02d".format(it.hour, it.minute) } ?: ask) {
        val now = java.time.LocalTime.now().plusHours(1)
        android.app.TimePickerDialog(context, { _, h, m -> at = java.time.LocalTime.of(h, m) }, now.hour, 0, true).show()
    }
    if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
}

/** A day of the next seven and a time: the drive is kept, with a reminder before it. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PlanLater(keeping: TripKeeping) {
    val c = LocalDmColors.current
    val context = androidx.compose.ui.platform.LocalContext.current
    val scope = androidx.compose.runtime.rememberCoroutineScope()
    var open by remember { mutableStateOf(false) }
    var arrive by remember { mutableStateOf(true) }
    var day by remember { mutableStateOf(java.time.LocalDate.now()) }
    var said by remember { mutableStateOf("") }
    TextLine(Glyph.Clock, "Plan this drive for later") { open = !open }
    if (!open) return
    Choice(listOf(true to "To be there at a time", false to "To leave at a time"), arrive) { arrive = it }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (i in 0L..6L) {
            val d = java.time.LocalDate.now().plusDays(i)
            val words = if (i == 0L) "Today" else if (i == 1L) "Tomorrow" else d.format(java.time.format.DateTimeFormatter.ofPattern("EEE d", java.util.Locale.UK))
            ColourPill(Glyph.Clock, words, Brand.Cobalt, c.route, on = d == day) { day = d }
        }
    }
    TextLine(Glyph.Clock, "Pick the time") {
        android.app.TimePickerDialog(context, { _, h, m ->
            said = "Working it out…"
            scope.launch { said = keeping.plan(day, java.time.LocalTime.of(h, m), arrive) }
        }, 9, 0, true).show()
    }
    if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
}

@Composable
private fun ChoiceRow(x: RouteChoice) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).toggleable(x.on, role = Role.Switch) { x.toggle() }.padding(horizontal = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(x.label, color = c.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
        DmSwitch(x.on, null)
    }
}

/** Every turn, with how far it is from [fromM] along the way. */
@Composable
internal fun TurnList(steps: List<Navigation.Step>, fromM: Double = 0.0) {
    val c = LocalDmColors.current
    for (s in steps) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        ManeuverIcon(s.type, s.turnDeg, c.text, 30.dp, "", s.ringArmsDeg, s.ringExitDeg)
        Text(s.text, color = c.text, fontSize = 15.sp, modifier = Modifier.weight(1f))
        if (s.atM > fromM) Text(turnDistanceText(s.atM - fromM), color = c.textMuted, fontSize = 14.sp)
    }
}
