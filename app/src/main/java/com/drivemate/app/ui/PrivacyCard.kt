package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.PrivacyReport
import com.drivemate.app.data.Settings
import com.drivemate.app.ui.theme.LocalDmColors

/** What may go over the internet, each for its own purpose; what is kept on this phone, to look at, send or throw away. */
@Composable
fun PrivacyCard(
    v: Settings.Values, onChange: ((Settings.Values) -> Settings.Values) -> Unit, kept: List<PrivacyReport.Kept>,
    /** The file as it would be sent, with the places in it or not. */
    export: (Boolean) -> String, onSend: (String) -> Unit,
) {
    val c = LocalDmColors.current
    var preview by remember { mutableStateOf<String?>(null) }
    var places by remember { mutableStateOf(false) }
    var armed by remember { mutableStateOf<String?>(null) }
    @Composable fun toggle(label: String, about: String, on: Boolean, enabled: Boolean = true, set: (Boolean) -> Unit) = Row(
        Modifier.fillMaxWidth().heightIn(min = 52.dp).toggleable(on, enabled = enabled, role = Role.Switch, onValueChange = set), verticalAlignment = Alignment.CenterVertically,
    ) {
        Column(Modifier.weight(1f).padding(end = 10.dp)) {
            Text(label, color = if (enabled) c.text else c.textMuted, fontSize = 16.sp)
            Text(about, color = c.textMuted, fontSize = 15.sp)
        }
        DmSwitch(on && enabled, null)
    }
    Column(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text("Privacy", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        Text("Routes, directions and search work on this phone alone. Nothing about you or your drives is sent to DriveMate" + if (v.shareReports && v.reportsServer.isNotBlank()) ". What you report goes to the server you set: ${v.reportsServer}." else ": there is nowhere for it to go.", color = c.textMuted, fontSize = 14.sp)
        toggle("Offline only", "Nothing goes over the internet. Only a map download you start yourself.", v.offlineOnly) { on -> onChange { it.copy(offlineOnly = on) } }
        Text("With your own keys", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
        val net = !v.offlineOnly
        toggle("Live traffic", "TomTom gets the route, and your phone's address on the internet.", v.onlineTraffic, net) { on -> onChange { it.copy(onlineTraffic = on) } }
        toggle("Online search", "TomTom or HERE gets what you type and about where you are.", v.onlineSearch, net) { on -> onChange { it.copy(onlineSearch = on) } }
        toggle("Free chargers now", "TomTom gets which charger you look at.", v.onlineChargers, net) { on -> onChange { it.copy(onlineChargers = on) } }
        toggle("Satellite pictures", "TomTom gets which part of the map you look at.", v.layers.satellite, net) { on -> onChange { it.copy(layers = it.layers.copy(satellite = on)) } }
        toggle("Weather on the way", "Open-Meteo gets places on your route, to about two miles.", v.weather, net) { on -> onChange { it.copy(weather = on) } }
        Text("Without a key", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
        toggle("Fuel prices", "GitHub gets your phone's address on the internet. The list is for the whole UK, so nobody learns where you are.", v.fuelPrices, net) { on -> onChange { it.copy(fuelPrices = on) } }
        Text("Kept on this phone", color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
        for (k in kept) Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(k.name, color = c.text, fontSize = 15.sp)
                Text(k.amount, color = c.textMuted, fontSize = 15.sp)
            }
            // Two taps, as for everything that cannot be got back.
            if (k.clear != null) TextButton(onClick = { if (armed == k.name) { k.clear.invoke(); armed = null } else armed = k.name }) {
                Text(if (armed == k.name) "Tap again" else "Delete", color = if (armed == k.name) c.alarm else c.route)
            }
        }
        TextButton(onClick = { places = false; preview = export(false) }) { Text("See it all as a file", color = c.route, fontSize = 16.sp) }
    }
    preview?.let { text ->
        AlertDialog(
            onDismissRequest = { preview = null }, title = { Text("What would be sent") },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    toggle("With my places in it", "Home, Work and the others, to the metre.", places) { on -> places = on; preview = export(on) }
                    Text(text, fontSize = 14.sp, modifier = Modifier.heightIn(max = 320.dp).verticalScroll(rememberScrollState()))
                }
            },
            confirmButton = { TextButton(onClick = { preview = null; onSend(text) }) { Text("Send it somewhere") } },
            dismissButton = { TextButton(onClick = { preview = null }) { Text("Close") } },
        )
    }
}
