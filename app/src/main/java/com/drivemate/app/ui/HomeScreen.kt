package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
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
import com.drivemate.app.ui.theme.LocalDmColors

/**
 * Home: the map following you, "Where to?", Home and Work, and recent places.
 * Until the offline data is on the phone, a card to download it.
 */
@Composable
fun HomeScreen(
    map: @Composable (Modifier) -> Unit,
    home: SavedPlace?,
    work: SavedPlace?,
    recents: List<SavedPlace>,
    estimate: GpsFilter.Estimate?,
    hasLocation: Boolean,
    dataReady: Boolean,
    offlineCard: @Composable () -> Unit,
    onAllowLocation: () -> Unit,
    onSearch: () -> Unit,
    onSetHome: () -> Unit,
    onSetWork: () -> Unit,
    onGo: (SavedPlace) -> Unit,
    onSettings: () -> Unit,
    onNearby: (com.drivemate.app.online.NearbyKind) -> Unit,
) {
    val c = LocalDmColors.current
    Box(Modifier.fillMaxSize().background(c.ground)) {
        map(Modifier.fillMaxSize())
        Column(Modifier.fillMaxSize().safeDrawingPadding().padding(12.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            // Where to?
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(
                    Modifier.weight(1f).heightIn(min = 56.dp).background(c.surface, RoundedCornerShape(28.dp))
                        .clickable(enabled = dataReady, onClick = onSearch).padding(horizontal = 18.dp)
                        .semantics { contentDescription = "Search for a place" },
                    verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
                ) {
                    GlyphIcon(Glyph.Search, c.textMuted)
                    Text(if (dataReady) "Where to?" else "Search needs the offline data", color = c.textMuted, fontSize = 18.sp)
                }
                RoundButton(Glyph.Gear, "Settings", onSettings)
            }
            if (dataReady) {
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    PlaceChip(Glyph.Home, home?.let { "Home" } ?: "Set Home", Modifier.weight(1f)) {
                        if (home != null) onGo(home) else onSetHome()
                    }
                    PlaceChip(Glyph.Work, work?.let { "Work" } ?: "Set Work", Modifier.weight(1f)) {
                        if (work != null) onGo(work) else onSetWork()
                    }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    for (k in com.drivemate.app.online.NearbyKind.entries) PlaceChip(Glyph.Pin, k.label, Modifier.weight(1f)) { onNearby(k) }
                }
            }
            Spacer(Modifier.weight(1f))
            if (!hasLocation) {
                Column(
                    Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text("DriveMate needs your location to guide you.", color = c.text, fontSize = 16.sp)
                    Button(onClick = onAllowLocation, colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand)) { Text("Allow location") }
                }
            } else if (estimate == null) {
                Text(
                    "Finding your position…", color = c.text, fontSize = 15.sp,
                    modifier = Modifier.background(c.surface, RoundedCornerShape(12.dp)).padding(horizontal = 12.dp, vertical = 8.dp),
                )
            }
            if (!dataReady) {
                offlineCard()
            } else if (recents.isNotEmpty()) {
                Column(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(vertical = 6.dp)) {
                    for (p in recents.take(3)) PlaceRow(Glyph.Clock, p.name, p.area) { onGo(p) }
                }
            }
        }
    }
}

@Composable
private fun PlaceChip(g: Glyph, label: String, modifier: Modifier, onClick: () -> Unit) {
    val c = LocalDmColors.current
    Row(
        modifier.heightIn(min = 48.dp).background(c.surface, RoundedCornerShape(24.dp)).clickable(onClick = onClick)
            .padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        GlyphIcon(g, c.route, 22.dp)
        Text(label, color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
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
