package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.ui.theme.Brand
import com.drivemate.app.ui.theme.LocalDmColors

/** How long it takes to get somewhere from here, worked out offline. */
data class TripTime(val seconds: Double, val metres: Double) {
    /** Close enough to be there already. */
    val here: Boolean get() = metres < 150.0
}

/**
 * The recent places to list under Home and Work. A place is the same as Home or Work only when both its latitude
 * and its longitude match, so two places on the same line of latitude are both kept.
 */
internal fun recentsToShow(home: SavedPlace?, work: SavedPlace?, recents: List<SavedPlace>): List<SavedPlace> =
    recents.filter { p -> listOfNotNull(home, work).none { it.lat == p.lat && it.lon == p.lon } }

/**
 * Home: the map for looking around, and docked at the bottom, where the thumb is, everything to set off with: search, fuel, parking and
 * charging, Home and Work with how long each takes now, then recent places. Pulled up it shows more places, pulled down more map. Until
 * the offline data is on the phone, a card to download it. Sideways or on a wide screen the sheet sits on the left.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun HomeScreen(
    /** Gets the boxes the cards cover, so no map label hides under them. */
    map: @Composable (Modifier, FloatArray) -> Unit,
    home: SavedPlace?,
    work: SavedPlace?,
    recents: List<SavedPlace> = emptyList(),
    /** Kept by the driver: before the recent ones. */
    favourites: List<SavedPlace> = emptyList(),
    /** Times from here, for the places worked out so far. */
    times: Map<SavedPlace, TripTime> = emptyMap(),
    estimate: GpsFilter.Estimate?,
    hasLocation: Boolean,
    dataReady: Boolean,
    offlineCard: @Composable () -> Unit,
    /** The road you are on, or "". */
    whereLine: String,
    onAllowLocation: () -> Unit,
    onSearch: () -> Unit,
    onSetHome: () -> Unit,
    onSetWork: () -> Unit,
    onGo: (SavedPlace) -> Unit,
    onSettings: () -> Unit,
    onNearby: (NearbyKind) -> Unit,
    /** Nearer (1) or further off (-1): for those who cannot pinch, in TalkBack's and the switches' menu of the map. */
    onZoom: (Int) -> Unit,
    onRecentre: () -> Unit = {},
    /** The map has been moved by hand: the way back to where the car is shows. */
    moved: Boolean = false,
    /** What a rough position is worth, while there is no GPS yet. */
    roughLine: String = "",
    /** It is where the phone last was, which may be far away. */
    roughOld: Boolean = false,
    /** Say where to: null where this phone cannot understand speech by itself. */
    mic: Mic? = null,
    /** Where the car was left, when it is a walk away. */
    parked: SavedPlace? = null, onWalk: () -> Unit = {}, onForgetCar: () -> Unit = {},
    /** The note about the car's place: level, bay. */
    onCarNote: (String) -> Unit = {},
    /** The place driven to, still a walk away from where the car was left. */
    /** How long ago it was left, and how sure the place is. */
    parkedNote: String = "",
    /** Drive with no destination: null while that cannot be done. */
    onJustDrive: (() -> Unit)? = null,
    /** Planned drives, saved routes and past drives. */
    onTrips: (() -> Unit)? = null,
    /** What the map shows over the roads. */
    onLayers: (() -> Unit)? = null,
    /** Where the driver usually goes at this time of the week. */
    usual: SavedPlace? = null,
    walkTo: SavedPlace? = null, onWalkThere: () -> Unit = {}, onForgetWalk: () -> Unit = {},
) {
    val c = LocalDmColors.current
    val boxes = remember { mutableStateMapOf<String, Rect>() }
    fun Modifier.covers(key: String) = onGloballyPositioned { boxes[key] = it.boundsInRoot() }
    // How much of the sheet shows: 0 search only, 1 as it opens, 2 with all the recent places.
    var level by rememberSaveable { mutableStateOf(1) }
    val top: @Composable (Modifier) -> Unit = { m ->
        TopRow(m.covers("top")) {
            GpsPill(when {
                !hasLocation -> Gps.Off
                estimate == null -> if (roughOld) Gps.Old else Gps.Finding
                estimate.coasting -> Gps.Finding
                else -> Gps.Ready
            }, if (estimate == null) roughLine else if (whereLine.isNotBlank()) "You're on $whereLine" else "")
            Row(
                Modifier.heightIn(min = 40.dp).background(c.sheet, CircleShape).border(1.dp, c.surfaceLine, CircleShape).padding(horizontal = 14.dp),
                verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Box(Modifier.rotate(45f)) { GlyphIcon(Glyph.Recentre, c.route, 16.dp) }
                Text("DriveMate", color = c.route, fontSize = 16.sp, fontWeight = FontWeight.Bold, maxLines = 1)
            }
            Box(
                Modifier.size(48.dp).clip(CircleShape).background(c.action).border(1.dp, c.surfaceLine, CircleShape).clickable(onClick = onSettings).semantics { contentDescription = "Settings" },
                contentAlignment = Alignment.Center,
            ) { GlyphIcon(Glyph.Cog, c.onAction, 26.dp) }
        }
    }
    val sheet: @Composable (Modifier, Int) -> Unit = { m, rows ->
        val kept = recentsToShow(home, work, favourites)
        val all = kept + recentsToShow(home, work, recents).filter { p -> kept.none(p::samePlace) }
        val more = all.size > rows
        DockedSheet(m.covers("places").then(sheetPull({ level = if (level == 0) 1 else if (more) 2 else 1 }, { level = maxOf(0, level - 1) })), spacing = 6.dp) {
            SheetHandle(if (level == 0 || (level == 1 && more)) "Show more" else "Show less") { level = if (level == 1) (if (more) 2 else 0) else 1 }
            Column(Modifier.weight(1f, fill = false).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                if (!hasLocation) Column(
                    Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).border(1.dp, c.surfaceLine, RoundedCornerShape(16.dp)).padding(12.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Text("DriveMate needs your location to guide you.", color = c.text, fontSize = 16.sp)
                    Button(onClick = onAllowLocation, modifier = Modifier.heightIn(min = 48.dp), colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) { Text("Allow location") }
                }
                SearchBar(dataReady, onSearch, mic)
                if (!dataReady) offlineCard()
                // Side by side, all three always whole on the screen; very large text takes a second line.
                if (dataReady) FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    for (k in NearbyKind.entries) when (k) {
                        NearbyKind.Fuel -> ColourPill(Glyph.Fuel, k.label, Brand.Amber, c.caution, Modifier.weight(1f)) { onNearby(k) }
                        NearbyKind.Parking -> ColourPill(Glyph.Parking, k.label, Brand.Violet, c.violet, Modifier.weight(1f)) { onNearby(k) }
                        NearbyKind.Charging -> ColourPill(Glyph.Charging, k.label, Brand.Emerald, c.ok, Modifier.weight(1f)) { onNearby(k) }
                        else -> {} // on the page that these open
                    }
                }
                if (dataReady && level > 0) {
                    if (usual != null && times[usual]?.here != true) UsualRow(usual, times[usual]) { onGo(usual) }
                    if (walkTo != null && estimate != null) WalkRow(walkTo, estimate, onWalkThere, onForgetWalk)
                    if (parked != null && estimate != null) CarRow(parked, parkedNote, estimate, onWalk, onForgetCar, onCarNote)
                    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        PlaceTile(Glyph.Home, "Home", home, home?.let { times[it] }, HOME, Modifier.weight(1f)) { if (home != null) onGo(home) else onSetHome() }
                        PlaceTile(Glyph.Work, "Work", work, work?.let { times[it] }, WORK, Modifier.weight(1f)) { if (work != null) onGo(work) else onSetWork() }
                    }
                    FlowRow(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        if (onJustDrive != null) ColourPill(Glyph.Car, "Just drive", if (c.dark) c.route else Brand.Cobalt, c.route, Modifier.weight(1f), onClick = onJustDrive)
                        ColourPill(Glyph.Pin, "Food and more", Brand.Violet, c.violet, Modifier.weight(1f)) { onNearby(NearbyKind.Food) }
                        if (onTrips != null) ColourPill(Glyph.Route, "Trips", Brand.Emerald, c.ok, Modifier.weight(1f), onClick = onTrips)
                    }
                    for (p in if (level == 2) all.take(kept.size + MOST_RECENTS) else all.take(rows)) RecentRow(p, times[p], p in kept) { onGo(p) }
                }
            }
        }
    }
    val back: @Composable (Modifier) -> Unit = { m ->
        if (moved || onLayers != null) Column(m.covers("back"), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            if (onLayers != null) RoundButton(Glyph.Layers, "Map layers", 52.dp, onClick = onLayers)
            if (moved) RoundButton(Glyph.Recentre, "Back to where I am", 52.dp, onClick = onRecentre)
        }
        else DisposableEffect(Unit) { boxes.remove("back"); onDispose {} }
    }
    BoxWithConstraints(Modifier.fillMaxSize().background(c.ground)) {
        val density = LocalDensity.current
        // The clock's strip as well: no place name runs under it.
        val clock = Rect(0f, 0f, with(density) { maxWidth.toPx() }, WindowInsets.statusBars.getTop(density).toFloat())
        map(Modifier.fillMaxSize().semantics {
            contentDescription = "Map"
            customActions = listOf(
                CustomAccessibilityAction("Zoom in") { onZoom(1); true }, CustomAccessibilityAction("Zoom out") { onZoom(-1); true },
                CustomAccessibilityAction("Back to where I am") { onRecentre(); true },
            )
        }, (boxes.values + clock).flatMap { listOf(it.left, it.top, it.right, it.bottom) }.toFloatArray())
        val clear = WindowInsets.safeDrawing
        val most = maxHeight * 0.82f
        if (maxWidth > maxHeight) Row(Modifier.fillMaxSize()) {
            sheet(Modifier.width(minOf(this@BoxWithConstraints.maxWidth * 0.46f, 440.dp)).align(Alignment.Bottom).heightIn(max = this@BoxWithConstraints.maxHeight * 0.96f),
                if (this@BoxWithConstraints.maxHeight >= 440.dp) 2 else 0)
            Column(Modifier.weight(1f).fillMaxHeight().windowInsetsPadding(clear.only(WindowInsetsSides.Vertical + WindowInsetsSides.End)).padding(10.dp)) {
                top(Modifier.fillMaxWidth())
                Spacer(Modifier.weight(1f))
                back(Modifier.align(Alignment.End))
            }
        } else Column(Modifier.fillMaxSize()) {
            top(Modifier.fillMaxWidth().windowInsetsPadding(clear.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal)).padding(10.dp))
            Spacer(Modifier.weight(1f))
            back(Modifier.align(Alignment.End).padding(10.dp))
            sheet(Modifier.fillMaxWidth().heightIn(max = most), if (this@BoxWithConstraints.maxHeight >= 700.dp) 2 else 1)
        }
    }
}

private const val MOST_RECENTS = 10
private val HOME = Brush.horizontalGradient(listOf(Brand.Sapphire, Brand.Cobalt))
private val WORK = Brush.horizontalGradient(listOf(Color(0xFF312E81), Brand.Violet))

/** One at each end and one in the middle, or as near to it as there is room; the middle one gives way where the three do not fit side by side. */
@Composable
private fun TopRow(modifier: Modifier, content: @Composable () -> Unit) = Layout(content, modifier) { all, room ->
    val free = room.copy(minWidth = 0, minHeight = 0)
    val end = all[2].measure(free)
    val start = all[0].measure(free.copy(maxWidth = maxOf(0, room.maxWidth - end.width - 8.dp.roundToPx())))
    val mid = all[1].measure(free)
    val tall = maxOf(start.height, end.height)
    layout(room.maxWidth, tall) {
        start.place(0, (tall - start.height) / 2)
        end.place(room.maxWidth - end.width, (tall - end.height) / 2)
        val gap = 8.dp.roundToPx()
        val first = start.width + gap
        val last = room.maxWidth - end.width - gap - mid.width
        if (first <= last) mid.place(((room.maxWidth - mid.width) / 2).coerceIn(first, last), (tall - mid.height) / 2)
    }
}

private enum class Gps(val words: String) { Ready("GPS Ready"), Finding("Finding GPS"), Old("Last place, finding GPS"), Off("Location is off") }

/** Whether the position can be relied on. [more] is for TalkBack: the road, or what a rough position is worth. */
@Composable
private fun GpsPill(g: Gps, more: String) {
    val c = LocalDmColors.current
    Row(
        Modifier.heightIn(min = 40.dp).background(c.sheet, CircleShape).border(1.dp, c.surfaceLine, CircleShape).padding(horizontal = 14.dp, vertical = 6.dp)
            .semantics(mergeDescendants = true) { if (more.isNotEmpty()) stateDescription = more },
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Box(Modifier.size(10.dp).background(when (g) { Gps.Ready -> Brand.Emerald; Gps.Off -> Brand.Coral; else -> Brand.Amber }, CircleShape))
        Text(g.words, color = c.text, fontSize = 14.sp, fontWeight = FontWeight.SemiBold, maxLines = 2)
    }
}

/** "Where to?", with a microphone where the phone can take down speech by itself. */
@Composable
private fun SearchBar(ready: Boolean, onSearch: () -> Unit, mic: Mic?) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 54.dp).clip(RoundedCornerShape(27.dp)).background(c.surface).border(2.dp, if (c.dark) c.route else Brand.Cobalt, RoundedCornerShape(27.dp))
            .clickable(enabled = ready, onClick = onSearch).padding(start = 18.dp, end = 3.dp)
            .semantics { contentDescription = "Search for a place" },
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        GlyphIcon(Glyph.Search, c.route, 22.dp)
        Text(if (!ready) "Download first" else if (mic?.listening == true) "Listening…" else "Where to?", color = c.text, fontSize = 18.sp,
            fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.weight(1f))
        if (ready && mic != null) Box(
            Modifier.size(48.dp).clip(CircleShape).background(if (mic.listening) c.route else Color.Transparent).clickable(onClick = mic.tap).semantics { contentDescription = "Say where to" },
            contentAlignment = Alignment.Center,
        ) { GlyphIcon(Glyph.Mic, if (mic.listening) c.onRoute else if (c.dark) Brand.CyanGlow else Color(0xFF0891B2), 24.dp) }
    }
}

/** Home or Work: a big button in its own colour, with how long it takes from here and when you would get there. */
@Composable
private fun PlaceTile(g: Glyph, name: String, place: SavedPlace?, time: TripTime?, colours: Brush, modifier: Modifier, onClick: () -> Unit) {
    Row(
        modifier.heightIn(min = 72.dp).clip(RoundedCornerShape(16.dp)).background(colours).clickable(onClick = onClick)
            .semantics { contentDescription = if (place == null) "Set $name" else "Drive to $name" }.padding(horizontal = 14.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        // Very large text needs the width more than the picture does.
        if (LocalDensity.current.fontScale < 1.6f) GlyphIcon(g, Color.White, 26.dp)
        Column {
            Text(name, color = Color(0xFFE0E7FF), fontSize = 14.sp, lineHeight = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
            val big = when {
                place == null -> "Set"
                time == null -> "Go"
                time.here -> "Here"
                else -> durationText(time.seconds)
            }
            Text(big, color = Color.White, fontSize = 21.sp, lineHeight = 25.sp, fontWeight = FontWeight.Bold, maxLines = 1)
            if (time != null && !time.here) Text("Arrive ${arrivalText(time.seconds)}", color = Color(0xFFE0E7FF), fontSize = 13.sp,
                lineHeight = 16.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
        }
    }
}

/** Where the driver usually goes about now, one tap away. */
@Composable
private fun UsualRow(p: SavedPlace, time: TripTime?, onGo: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 60.dp).clip(RoundedCornerShape(14.dp)).background(c.surfaceLine).clickable(onClick = onGo)
            .semantics { contentDescription = "Drive to ${p.name}, where you usually go about now" }.padding(horizontal = 12.dp, vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        GlyphIcon(Glyph.Clock, c.route, 24.dp)
        Column(Modifier.weight(1f)) {
            Text(p.name, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text("Where you usually go about now", color = c.textMuted, fontSize = 14.sp)
        }
        if (time != null) Text(durationText(time.seconds), color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
}

/** On from the car on foot, to where the drive was going. */
@Composable
private fun WalkRow(p: SavedPlace, e: GpsFilter.Estimate, onWalk: () -> Unit, onForget: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp).clip(RoundedCornerShape(14.dp)).background(c.surfaceLine).clickable(onClick = onWalk)
            .semantics { contentDescription = "Walk the rest" }.padding(start = 12.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        GlyphIcon(Glyph.Pin, c.route, 24.dp)
        Text("Walk to ${p.name}: ${turnDistanceText(near(e.lat, e.lon, p.lat, p.lon))} ${pointOfCompass(e.lat, e.lon, p.lat, p.lon)}", Modifier.weight(1f), color = c.text, fontSize = 16.sp,
            fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis)
        RoundButton(Glyph.Close, "No walk needed", 48.dp, onClick = onForget)
    }
}

/** The way back to the car: how far, which way, and what the driver noted of the place. */
@Composable
private fun CarRow(p: SavedPlace, since: String, e: GpsFilter.Estimate, onWalk: () -> Unit, onForget: () -> Unit, onNote: (String) -> Unit) {
    val c = LocalDmColors.current
    var asking by remember { androidx.compose.runtime.mutableStateOf(false) }
    if (asking) {
        var note by remember { androidx.compose.runtime.mutableStateOf(p.area) }
        androidx.compose.material3.AlertDialog(
            onDismissRequest = { asking = false }, title = { Text("Where is the car?") },
            text = { androidx.compose.material3.OutlinedTextField(note, { note = it.take(60) }, label = { Text("Level, bay, zone") }, singleLine = true) },
            confirmButton = { androidx.compose.material3.TextButton(onClick = { asking = false; onNote(note.trim()) }) { Text("Save") } },
            dismissButton = { androidx.compose.material3.TextButton(onClick = { asking = false }) { Text("Cancel") } },
        )
    }
    Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp).clip(RoundedCornerShape(14.dp)).background(c.surfaceLine).clickable(onClick = onWalk)
            .semantics { contentDescription = "Back to the car" }.padding(start = 12.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        GlyphIcon(Glyph.Parking, c.route, 24.dp)
        Column(Modifier.weight(1f)) {
            Text("Your car: ${turnDistanceText(near(e.lat, e.lon, p.lat, p.lon))} ${pointOfCompass(e.lat, e.lon, p.lat, p.lon)}", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold, maxLines = 2)
            Text(listOf(p.area, p.name, since).filter { it.isNotBlank() }.joinToString(" \u00B7 "), color = c.textMuted, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        RoundButton(Glyph.Note, "Note the level or bay", 48.dp) { asking = true }
        RoundButton(Glyph.Close, "Forget where the car is", 48.dp, onClick = onForget)
    }
}

internal fun pointOfCompass(lat: Double, lon: Double, toLat: Double, toLon: Double): String {
    val deg = Math.toDegrees(kotlin.math.atan2((toLon - lon) * kotlin.math.cos(Math.toRadians(lat)), toLat - lat))
    return listOf("north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west")[Math.floorMod(Math.round(deg / 45).toInt(), 8)]
}

@Composable
private fun RecentRow(p: SavedPlace, time: TripTime?, favourite: Boolean, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp).clip(RoundedCornerShape(14.dp)).clickable(onClick = onClick).padding(horizontal = 8.dp, vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        GlyphIcon(if (favourite) Glyph.Star else Glyph.Clock, if (favourite) c.caution else c.textMuted, 22.dp)
        Column(Modifier.weight(1f)) {
            Text(p.name, color = c.text, fontSize = 16.sp, lineHeight = 20.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (p.area.isNotEmpty()) Text(p.area, color = c.textMuted, fontSize = 13.sp, lineHeight = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        if (time != null) Text(if (time.here) "Here" else durationText(time.seconds), color = c.text, fontSize = 16.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
}

/** A tappable place: icon, name, and where it is. Three lines each, so large text still shows the whole of a long name. */
@Composable
fun PlaceRow(g: Glyph, name: String, area: String, right: String = "", onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 60.dp).clickable(onClick = onClick).padding(horizontal = 16.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        GlyphIcon(g, c.textMuted, 22.dp)
        Column(Modifier.weight(1f)) {
            Text(name, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 3, overflow = TextOverflow.Ellipsis)
            if (area.isNotEmpty()) Text(area, color = c.textMuted, fontSize = 14.sp, maxLines = 3, overflow = TextOverflow.Ellipsis)
        }
        if (right.isNotEmpty()) Text(right, color = c.textMuted, fontSize = 14.sp)
    }
}
