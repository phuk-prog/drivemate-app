package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.map.MapPacks
import com.drivemate.app.ui.theme.LocalDmColors

/** Detailed map regions: the one you are in first, each with its size and a download or delete button. */
@Composable
fun MapsCard(
    ui: MapPacks.Ui,
    hereLat: Double?,
    hereLon: Double?,
    onRefresh: () -> Unit,
    onDownload: (MapPacks.Pack, Boolean) -> Unit,
    onDelete: (MapPacks.Pack) -> Unit,
    /** The driver wants no map over mobile data. */
    wifiOnly: Boolean = false,
) {
    val c = LocalDmColors.current
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        Text("Detailed maps", color = c.text, fontSize = 20.sp, fontWeight = FontWeight.Bold)
        Text(
            "The UK overview is built in. Add a region for every street and building there. Works offline once downloaded. Wi-Fi is cheaper, but mobile data works too.",
            color = c.textMuted, fontSize = 14.sp,
        )
        if (ui.packs.isEmpty()) {
            ui.catalogueError?.let { Text(it, color = c.caution, fontSize = 14.sp) }
            Button(onClick = onRefresh, enabled = !ui.loading, colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) {
                Text(if (ui.loading) "Getting the list…" else "Show regions")
            }
            return@Column
        }
        // Deleting takes two taps, as for the offline data.
        var armed by remember { mutableStateOf<String?>(null) }
        val here = if (hereLat != null && hereLon != null) ui.packs.filter { it.contains(hereLat, hereLon) } else emptyList()
        val ordered = here + ui.packs.filter { it !in here }
        for (p in ordered) {
            val st = ui.status[p.id] ?: MapPacks.Status.NotOnPhone
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                Column(Modifier.weight(1f)) {
                    Text(p.name + if (p in here) " · you are here" else "", color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
                    val line = when (st) {
                        is MapPacks.Status.Downloading -> "Downloading ${st.done * 100 / maxOf(st.total, 1)}% of ${p.bytes / 1_000_000} MB"
                        MapPacks.Status.Checking -> "Checking…"
                        MapPacks.Status.OnPhone -> if (armed == p.id) "Tap again to delete this map" else "On this phone · ${p.bytes / 1_000_000} MB"
                        MapPacks.Status.WaitingForWifi -> (if (wifiOnly) "Only on Wi-Fi, as set below" else "You're on mobile data: Wi-Fi is cheaper") + " · ${p.bytes / 1_000_000} MB"
                        is MapPacks.Status.Failed -> st.message
                        MapPacks.Status.NotOnPhone -> "${p.bytes / 1_000_000} MB"
                    }
                    Text(line, color = if (st is MapPacks.Status.Failed) c.caution else c.textMuted, fontSize = 15.sp)
                }
                when (st) {
                    MapPacks.Status.OnPhone -> OutlinedButton(
                        onClick = { if (armed == p.id) { armed = null; onDelete(p) } else armed = p.id }, modifier = Modifier.heightIn(min = 44.dp),
                    ) { Text(if (armed == p.id) "Tap again" else "Delete", color = c.text) }
                    is MapPacks.Status.Downloading, MapPacks.Status.Checking -> OutlinedButton(onClick = { onDelete(p) }, modifier = Modifier.heightIn(min = 44.dp)) { Text("Stop", color = c.text) }
                    MapPacks.Status.WaitingForWifi -> Button(
                        onClick = { onDownload(p, !wifiOnly) }, modifier = Modifier.heightIn(min = 44.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction),
                    ) { Text(if (wifiOnly) "Try again" else "Use mobile data") }
                    // On mobile data it asks first; Wi-Fi is never required.
                    else -> Button(
                        onClick = { onDownload(p, false) }, modifier = Modifier.heightIn(min = 44.dp),
                        colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction),
                    ) { Text("Download") }
                }
            }
        }
    }
}
