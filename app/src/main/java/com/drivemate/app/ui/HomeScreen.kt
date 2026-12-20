package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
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
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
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

/**
 * Home: the map, flat and a little zoomed out for looking around, with a slim
 * search bar, one scrolling row of shortcuts (Home, Work, Fuel, Parking,
 * Charging), zoom buttons, and a strip saying where you are. Recent places
 * live in search. Until the offline data is on the phone, a card to download it.
 */
@Composable
fun HomeScreen(
    map: @Composable (Modifier) -> Unit,
    home: SavedPlace?,
    work: SavedPlace?,
    estimate: GpsFilter.Estimate?,
    hasLocation: Boolean,
    dataReady: Boolean,
    offlineCard: @Composable () -> Unit,
    /** The road you are on (or ""), and when the map's look changes: "Day map until 15:54 (sunset)". */
    whereLine: String,
    onAllowLocation: () -> Unit,
    onSearch: () -> Unit,
    onSetHome: () -> Unit,
    onSetWork: () -> Unit,
    onGo: (SavedPlace) -> Unit,
    onSettings: () -> Unit,
    onNearby: (NearbyKind) -> Unit,
    onZoom: (Int) -> Unit,
) {
    val c = LocalDmColors.current
    Box(Modifier.fillMaxSize().background(c.ground)) {
        map(Modifier.fillMaxSize())
        Column(Modifier.fillMaxSize().safeDrawingPadding().padding(10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(
                    Modifier.weight(1f).heightIn(min = 48.dp).background(c.surface, RoundedCornerShape(24.dp))
                        .clickable(enabled = dataReady, onClick = onSearch).padding(horizontal = 16.dp)
                        .semantics { contentDescription = "Search for a place" },
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp),
                ) {
                    GlyphIcon(Glyph.Search, c.textMuted, 20.dp)
                    Text(if (dataReady) "Where to?" else "Search needs the offline data", color = c.textMuted, fontSize = 16.sp)
                }
                RoundButton(Glyph.Gear, "Settings", 48.dp, onSettings)
            }
            if (dataReady) {
                Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Chip(Glyph.Home, home?.let { "Home" } ?: "Set Home") { if (home != null) onGo(home) else onSetHome() }
                    Chip(Glyph.Work, work?.let { "Work" } ?: "Set Work") { if (work != null) onGo(work) else onSetWork() }
                    for (k in NearbyKind.entries) {
                        val g = when (k) { NearbyKind.Fuel -> Glyph.Fuel; NearbyKind.Parking -> Glyph.Parking; NearbyKind.Charging -> Glyph.Charging }
                        Chip(g, k.label) { onNearby(k) }
                    }
                }
            }
            Spacer(Modifier.weight(1f))
            // Zoom, on the right above the strip.
            Column(Modifier.align(Alignment.End), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                RoundButton(Glyph.Plus, "Zoom in", 44.dp) { onZoom(1) }
                RoundButton(Glyph.Minus, "Zoom out", 44.dp) { onZoom(-1) }
            }
            if (!hasLocation) {
                Column(
                    Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text("DriveMate needs your location to guide you.", color = c.text, fontSize = 16.sp)
                    Button(onClick = onAllowLocation, colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand)) { Text("Allow location") }
                }
            }
            if (!dataReady) offlineCard()
            val line = when {
                !hasLocation -> ""
                estimate == null -> "Finding your position…"
                else -> whereLine
            }
            if (line.isNotEmpty()) {
                Text(
                    line, color = c.text, fontSize = 14.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(14.dp)).padding(horizontal = 14.dp, vertical = 10.dp),
                )
            }
        }
    }
}

@Composable
private fun Chip(g: Glyph, label: String, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.heightIn(min = 40.dp).background(c.surface, RoundedCornerShape(20.dp)).clickable(onClick = onClick)
            .padding(horizontal = 14.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        GlyphIcon(g, c.route, 18.dp)
        Text(label, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold, maxLines = 1)
    }
}

/** A tappable place: icon, name, and where it is. */
@Composable
fun PlaceRow(g: Glyph, name: String, area: String, right: String = "", onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 60.dp).clickable(onClick = onClick).padding(horizontal = 16.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        GlyphIcon(g, c.textMuted, 22.dp)
        Column(Modifier.weight(1f)) {
            Text(name, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            if (area.isNotEmpty()) Text(area, color = c.textMuted, fontSize = 14.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        if (right.isNotEmpty()) Text(right, color = c.textMuted, fontSize = 14.sp)
    }
}
