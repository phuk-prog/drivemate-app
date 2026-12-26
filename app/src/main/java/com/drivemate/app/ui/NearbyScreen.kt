package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.online.ChargingNow
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.online.OnlinePlace
import com.drivemate.app.ui.theme.LocalDmColors
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** One nearby place to show: from the offline map, or from the online provider. */
data class NearbyPlace(val name: String, val area: String, val lat: Double, val lon: Double, val distanceM: Double, val chargingId: String?)

/**
 * Fuel, parking and EV charging near a point (the car, or the destination on
 * arrival). Offline from the map; with a key, online too, and EV chargers show
 * how many are free now (TomTom).
 */
@Composable
fun NearbyScreen(
    first: NearbyKind,
    title: String,
    offline: (NearbyKind) -> List<NearbyPlace>,
    online: ((NearbyKind) -> List<OnlinePlace>)?,
    chargingNow: ((String) -> ChargingNow?)?,
    onBack: () -> Unit,
    onPick: (SavedPlace) -> Unit,
) {
    val c = LocalDmColors.current
    var kind by remember { mutableStateOf(first) }
    var places by remember { mutableStateOf<List<NearbyPlace>>(emptyList()) }
    var loading by remember { mutableStateOf(true) }
    val free = remember { mutableStateMapOf<String, ChargingNow>() }
    LaunchedEffect(kind) {
        loading = true
        val off = withContext(Dispatchers.Default) { offline(kind) }
        places = off
        if (online != null) {
            val on = withContext(Dispatchers.IO) { online(kind) }.map { NearbyPlace(it.name, it.area, it.lat, it.lon, it.distanceM, it.chargingId) }
            // Online first for EV charging (it knows what's free); otherwise add what the map lacks.
            places = if (kind == NearbyKind.Charging && on.isNotEmpty()) on else (off + on.filter { o ->
                off.none { com.drivemate.app.ui.near(it.lat, it.lon, o.lat, o.lon) < 80 }
            }).sortedBy { it.distanceM }
            if (chargingNow != null) {
                for (p in places.take(10)) {
                    val id = p.chargingId ?: continue
                    withContext(Dispatchers.IO) { chargingNow(id) }?.let { free[id] = it }
                }
            }
        }
        loading = false
    }
    Column(Modifier.fillMaxSize().background(c.ground).safeDrawingPadding()) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            RoundButton(Glyph.Back, "Back", onClick = onBack)
            Text(title, color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold)
        }
        Row(Modifier.padding(horizontal = 12.dp), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (k in NearbyKind.entries) {
                val on = k == kind
                Box(
                    Modifier.heightIn(min = 44.dp).background(if (on) c.action else c.surface, RoundedCornerShape(22.dp))
                        .border(1.dp, if (on) c.action else c.surfaceLine, RoundedCornerShape(22.dp))
                        .clickable { kind = k }.padding(horizontal = 16.dp, vertical = 10.dp),
                    contentAlignment = Alignment.Center,
                ) { Text(k.label, color = if (on) c.onAction else c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold) }
            }
        }
        LazyColumn(Modifier.fillMaxSize().padding(top = 8.dp)) {
            if (places.isEmpty()) {
                item {
                    Text(
                        if (loading) "Looking…" else "None found nearby on the map." + if (online == null) " A TomTom or HERE key in Settings, under Advanced, can find more." else "",
                        color = c.textMuted, fontSize = 15.sp, modifier = Modifier.padding(20.dp),
                    )
                }
            }
            items(places) { p ->
                val f = p.chargingId?.let { free[it] }
                val area = listOfNotNull(
                    f?.let { "${it.available} of ${it.total} free" + if (it.kinds.isNotEmpty()) " · ${it.kinds.joinToString(", ")}" else "" },
                    p.area.takeIf { it.isNotEmpty() },
                ).joinToString(" · ")
                PlaceRow(Glyph.Pin, p.name, area, if (p.distanceM >= 0) distanceText(p.distanceM) else "") {
                    onPick(SavedPlace(p.name, p.area, p.lat, p.lon))
                }
            }
        }
    }
}

/** Rough metres between two points (enough to spot the same place twice). */
fun near(lat1: Double, lon1: Double, lat2: Double, lon2: Double): Double {
    val dy = (lat2 - lat1) * 111_320.0
    val dx = (lon2 - lon1) * 111_320.0 * Math.cos(Math.toRadians(lat1))
    return Math.hypot(dx, dy)
}
