package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.EvRange
import com.drivemate.app.online.NearbyKind
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.theme.LocalDmColors
import kotlin.math.roundToInt

/** Fuel, food and the like along the way, each with what stopping there costs. [find]: the places of a kind; [pick]: goes there, null when done, else why not. */
class OnTheWay(val find: suspend (NearbyKind) -> List<RoutingController.OnTheWay>, /** Pence a litre at a filling station, or null. */ val pence: (Double, Double) -> Double? = { _, _ -> null }, val pick: (RoutingController.OnTheWay) -> String?)

internal const val FUEL_NOTE = "Prices a litre, as the station last reported them. Check the sign before you turn in. Contains public sector information licensed under the Open Government Licence v3.0. Data via fuelpricetoday.co.uk."

/** "+6 min", or that it costs nothing worth telling. */
internal fun extraText(seconds: Double): String = (seconds / 60).roundToInt().let { if (it < 1) "on your way" else "+$it min" }

@Composable
fun OnTheWayList(way: OnTheWay, first: NearbyKind = NearbyKind.Fuel, /** No further on than this can be reached. */ withinM: Double = Double.MAX_VALUE, onDone: () -> Unit = {}) {
    val c = LocalDmColors.current
    var kind by remember { mutableStateOf(first) }
    var found by remember { mutableStateOf<List<RoutingController.OnTheWay>?>(null) }
    var problem by remember { mutableStateOf<String?>(null) }
    LaunchedEffect(kind) { found = null; problem = null; found = way.find(kind) }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        KindChips(kind) { kind = it }
        val all = found
        val near = all?.filter { it.aheadM <= withinM }
        if (near == null) Text("Looking along the way…", color = c.textMuted, fontSize = 15.sp)
        else if (near.isEmpty()) Text(if (all.isEmpty()) "None on the way that the map knows of." else "None within your range that the map knows of.", color = c.textMuted, fontSize = 15.sp)
        val prices = if (kind != NearbyKind.Fuel) emptyMap() else near.orEmpty().mapNotNull { p -> way.pence(p.place.lat, p.place.lon)?.let { p to it } }.toMap()
        val least = prices.values.minOrNull()?.takeIf { prices.size > 1 }
        // On a long road what matters is how far it is from one to the next.
        if (kind == NearbyKind.Rest && near.orEmpty().size > 1) Text("Services in " + near.orEmpty().take(4).joinToString(", then ") { distanceText(it.aheadM) }, color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
        for (p in near.orEmpty()) Row(
            Modifier.fillMaxWidth().heightIn(min = 60.dp).clip(RoundedCornerShape(14.dp)).background(c.surfaceLine).clickable(role = Role.Button) { problem = way.pick(p); if (problem == null) onDone() }.padding(horizontal = 14.dp, vertical = 8.dp),
            verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Column(Modifier.weight(1f)) {
                Text(p.place.name.ifBlank { kind.label }, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                Text("${distanceText(p.aheadM)} ahead" + if (p.extraM >= 160) " \u00B7 ${distanceText(p.extraM)} further" else "", color = c.textMuted, fontSize = 14.sp)
            }
            Column(horizontalAlignment = Alignment.End) {
                prices[p]?.let { Text(com.drivemate.app.online.FuelPrices.text(it), color = if (it == least) c.ok else c.text, fontSize = 19.sp, fontWeight = FontWeight.Bold) }
                if (prices[p] != null && prices[p] == least) Text("Cheapest here", color = c.ok, fontSize = 14.sp, fontWeight = FontWeight.SemiBold)
                Text(extraText(p.extraS), color = c.violet, fontSize = if (prices[p] == null) 17.sp else 15.sp, fontWeight = FontWeight.Bold)
            }
        }
        if (prices.isNotEmpty()) Text(FUEL_NOTE, color = c.textMuted, fontSize = 15.sp)
        if (kind == NearbyKind.Charging && !near.isNullOrEmpty()) Text("The map does not know whether a charger works, is free, or fits your plug. Check before you count on it.", color = c.textMuted, fontSize = 15.sp)
        problem?.let { Text(it, color = c.alarm, fontSize = 15.sp, fontWeight = FontWeight.SemiBold) }
    }
}

@Composable
internal fun KindChips(now: NearbyKind, onPick: (NearbyKind) -> Unit) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (k in NearbyKind.entries) {
            val on = k == now
            Box(
                Modifier.heightIn(min = 48.dp).clip(RoundedCornerShape(24.dp)).background(if (on) c.action else c.surface).border(1.dp, if (on) c.action else c.surfaceLine, RoundedCornerShape(24.dp))
                    .selectable(on, role = Role.Tab) { onPick(k) }.padding(horizontal = 16.dp, vertical = 10.dp),
                contentAlignment = Alignment.Center,
            ) { Text(k.label, color = if (on) c.onAction else c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold) }
        }
    }
}

/** What the driver's own figures say of a way this long. [short]: it needs a charge first. */
internal class RangeWords(val text: String, val short: Boolean)

internal fun rangeWords(e: EvRange, metres: Double, nowMs: Long): RangeWords? {
    if (!e.set) return null
    val left = e.leftPct(metres)
    val guess = if (e.old(nowMs)) " The charge you gave is from a while ago: check it in Settings." else ""
    return if (left < e.reservePct) RangeWords("Charge on the way: with ${e.chargePct}% you can count on about ${distanceText(e.usableM())}, keeping ${e.reservePct}%. An estimate.$guess", true)
    else RangeWords("About $left% left when you arrive. An estimate.$guess", false)
}
