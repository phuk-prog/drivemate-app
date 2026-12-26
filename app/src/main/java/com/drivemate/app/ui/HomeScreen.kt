package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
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
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.boundsInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.GpsFilter
import com.drivemate.app.online.NearbyKind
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
 * Home: the map for looking around, with search and Fuel / Parking / Charging on top, and at the bottom the places
 * you go to most: Home and Work with how long each takes now, then recent places. Until the offline data is on the
 * phone, a card to download it. Sideways or on a wide screen the cards sit on the left.
 */
@Composable
fun HomeScreen(
    /** Gets the boxes the cards cover, so no map label hides under them. */
    map: @Composable (Modifier, FloatArray) -> Unit,
    home: SavedPlace?,
    work: SavedPlace?,
    recents: List<SavedPlace> = emptyList(),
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
    onZoom: (Int) -> Unit,
    onRecentre: () -> Unit = {},
    /** What a rough position is worth, while there is no GPS yet. */
    roughLine: String = "",
    /** Where the car was left, when it is a walk away. */
    parked: SavedPlace? = null, onWalk: () -> Unit = {}, onForgetCar: () -> Unit = {},
    /** The note about the car's place: level, bay. */
    onCarNote: (String) -> Unit = {},
    /** The place driven to, still a walk away from where the car was left. */
    walkTo: SavedPlace? = null, onWalkThere: () -> Unit = {}, onForgetWalk: () -> Unit = {},
) {
    val c = LocalDmColors.current
    val boxes = remember { mutableStateMapOf<String, Rect>() }
    fun Modifier.covers(key: String) = onGloballyPositioned { boxes[key] = it.boundsInRoot() }
    val top: @Composable (Modifier) -> Unit = { m ->
        Column(m.covers("top"), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(
                    Modifier.weight(1f).heightIn(min = 54.dp).clip(RoundedCornerShape(27.dp)).background(c.surface)
                        .border(1.5.dp, c.surfaceLine, RoundedCornerShape(27.dp))
                        .clickable(enabled = dataReady, onClick = onSearch).padding(horizontal = 18.dp)
                        .semantics { contentDescription = "Search for a place" },
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    GlyphIcon(Glyph.Search, c.route, 22.dp)
                    Text(if (dataReady) "Where to?" else "Download first", color = c.text, fontSize = 18.sp,
                        fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                }
                RoundButton(Glyph.Gear, "Settings", 54.dp, onSettings)
            }
            // Equal widths, so all three are always whole on the screen.
            if (dataReady) Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                for (k in NearbyKind.entries) {
                    val g = when (k) { NearbyKind.Fuel -> Glyph.Fuel; NearbyKind.Parking -> Glyph.Parking; NearbyKind.Charging -> Glyph.Charging }
                    Chip(g, k.label, Modifier.weight(1f)) { onNearby(k) }
                }
            }
        }
    }
    val places: @Composable (Modifier, Int) -> Unit = { m, rows ->
        Column(m.covers("places"), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            if (!hasLocation) Column(
                Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(20.dp)).padding(16.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                Text("DriveMate needs your location to guide you.", color = c.text, fontSize = 16.sp)
                Button(onClick = onAllowLocation, colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand)) { Text("Allow location") }
            }
            if (!dataReady) offlineCard()
            // On a short screen the location question comes first: without it there is nowhere to start from.
            if (dataReady && (hasLocation || rows > 0)) Column(
                Modifier.fillMaxWidth().clip(RoundedCornerShape(24.dp)).background(c.surface)
                    .border(1.5.dp, c.surfaceLine, RoundedCornerShape(24.dp)).padding(12.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                if (walkTo != null && estimate != null) WalkRow(walkTo, estimate, onWalkThere, onForgetWalk)
                if (parked != null && estimate != null) CarRow(parked, estimate, onWalk, onForgetCar, onCarNote)
                val where = when {
                    !hasLocation -> ""
                    estimate == null -> roughLine.ifEmpty { "Finding your position…" }
                    whereLine.isNotBlank() -> "You're on $whereLine"
                    else -> ""
                }
                if (where.isNotEmpty()) Text(where, color = c.textMuted, fontSize = 14.sp, fontWeight = FontWeight.SemiBold,
                    maxLines = 1, overflow = TextOverflow.Ellipsis, modifier = Modifier.padding(horizontal = 6.dp))
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    PlaceTile(Glyph.Home, "Home", home, home?.let { times[it] }, Modifier.weight(1f)) { if (home != null) onGo(home) else onSetHome() }
                    PlaceTile(Glyph.Work, "Work", work, work?.let { times[it] }, Modifier.weight(1f)) { if (work != null) onGo(work) else onSetWork() }
                }
                for (p in recentsToShow(home, work, recents).take(rows))
                    RecentRow(p, times[p]) { onGo(p) }
            }
        }
    }
    val buttons: @Composable (Modifier) -> Unit = { m ->
        Column(m.covers("buttons"), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            RoundButton(Glyph.Plus, "Zoom in", 48.dp) { onZoom(1) }
            RoundButton(Glyph.Minus, "Zoom out", 48.dp) { onZoom(-1) }
            RoundButton(Glyph.Recentre, "Back to where I am", 48.dp, onRecentre)
        }
    }
    BoxWithConstraints(Modifier.fillMaxSize().background(c.ground)) {
        val density = LocalDensity.current
        // The clock's strip as well: no place name runs under it.
        val clock = Rect(0f, 0f, with(density) { maxWidth.toPx() }, WindowInsets.statusBars.getTop(density).toFloat())
        map(Modifier.fillMaxSize(), (boxes.values + clock).flatMap { listOf(it.left, it.top, it.right, it.bottom) }.toFloatArray())
        if (maxWidth > maxHeight) Row(Modifier.fillMaxSize().safeDrawingPadding().padding(10.dp)) {
            Column(Modifier.width(minOf(this@BoxWithConstraints.maxWidth * 0.44f, 420.dp)).fillMaxHeight()) {
                top(Modifier.fillMaxWidth())
                Spacer(Modifier.weight(1f))
                places(Modifier.fillMaxWidth(), if (this@BoxWithConstraints.maxHeight >= 440.dp) 2 else 0)
            }
            Spacer(Modifier.weight(1f))
            buttons(Modifier.align(Alignment.Bottom))
        } else Column(Modifier.fillMaxSize().safeDrawingPadding().padding(10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            top(Modifier.fillMaxWidth())
            Spacer(Modifier.weight(1f))
            buttons(Modifier.align(Alignment.End))
            places(Modifier.fillMaxWidth(), if (this@BoxWithConstraints.maxHeight >= 700.dp) 2 else 1)
        }
    }
}

/** Home or Work: a big button with how long it takes from here, and when you would get there. */
@Composable
private fun PlaceTile(g: Glyph, name: String, place: SavedPlace?, time: TripTime?, modifier: Modifier, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        modifier.heightIn(min = 72.dp).clip(RoundedCornerShape(16.dp)).background(c.brand).clickable(onClick = onClick)
            .semantics { contentDescription = if (place == null) "Set $name" else "Drive to $name" }.padding(horizontal = 14.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        GlyphIcon(g, c.onBrand, 26.dp)
        Column {
            Text(name, color = Color(0xFFC9D8EE), fontSize = 14.sp, lineHeight = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
            val big = when {
                place == null -> "Set"
                time == null -> "Go"
                time.here -> "Here"
                else -> durationText(time.seconds)
            }
            Text(big, color = c.onBrand, fontSize = 21.sp, lineHeight = 25.sp, fontWeight = FontWeight.Bold, maxLines = 1)
            if (time != null && !time.here) Text("Arrive ${arrivalText(time.seconds)}", color = Color(0xFF9CCBFF), fontSize = 13.sp,
                lineHeight = 16.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
        }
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
        RoundButton(Glyph.Close, "No walk needed", 48.dp, onForget)
    }
}

/** The way back to the car: how far, which way, and what the driver noted of the place. */
@Composable
private fun CarRow(p: SavedPlace, e: GpsFilter.Estimate, onWalk: () -> Unit, onForget: () -> Unit, onNote: (String) -> Unit) {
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
            Text(listOf(p.area, p.name).filter { it.isNotBlank() }.joinToString(" \u00B7 "), color = c.textMuted, fontSize = 13.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        RoundButton(Glyph.Note, "Note the level or bay", 48.dp) { asking = true }
        RoundButton(Glyph.Close, "Forget where the car is", 48.dp, onForget)
    }
}

internal fun pointOfCompass(lat: Double, lon: Double, toLat: Double, toLon: Double): String {
    val deg = Math.toDegrees(kotlin.math.atan2((toLon - lon) * kotlin.math.cos(Math.toRadians(lat)), toLat - lat))
    return listOf("north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west")[Math.floorMod(Math.round(deg / 45).toInt(), 8)]
}

@Composable
private fun RecentRow(p: SavedPlace, time: TripTime?, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp).clip(RoundedCornerShape(14.dp)).clickable(onClick = onClick).padding(horizontal = 8.dp, vertical = 4.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        GlyphIcon(Glyph.Clock, c.textMuted, 22.dp)
        Column(Modifier.weight(1f)) {
            Text(p.name, color = c.text, fontSize = 16.sp, lineHeight = 20.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (p.area.isNotEmpty()) Text(p.area, color = c.textMuted, fontSize = 13.sp, lineHeight = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        if (time != null) Text(if (time.here) "Here" else durationText(time.seconds), color = c.text, fontSize = 16.sp, fontWeight = FontWeight.Bold, maxLines = 1)
    }
}

@Composable
private fun Chip(g: Glyph, label: String, modifier: Modifier, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        modifier.heightIn(min = 48.dp).clip(RoundedCornerShape(24.dp)).background(c.surface)
            .border(1.5.dp, c.surfaceLine, RoundedCornerShape(24.dp)).clickable(onClick = onClick).padding(horizontal = 8.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(7.dp, Alignment.CenterHorizontally),
    ) {
        GlyphIcon(g, c.route, 20.dp)
        Text(label, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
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
