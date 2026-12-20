package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.Settings
import com.drivemate.app.engine.Engine
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.ui.theme.ThemeChoice

/** Settings: look, voice, routes to avoid, saved places, offline data, maps, GPS check, about. */
@Composable
fun SettingsScreen(
    v: Settings.Values,
    onChange: ((Settings.Values) -> Settings.Values) -> Unit,
    offlineCard: @Composable () -> Unit,
    mapsCard: @Composable () -> Unit,
    gpsCard: @Composable () -> Unit,
    onBack: () -> Unit,
) {
    val c = LocalDmColors.current
    Column(Modifier.fillMaxSize().background(c.ground).safeDrawingPadding()) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            RoundButton(Glyph.Back, "Back", onBack)
            Text("Settings", color = c.text, fontSize = 24.sp, fontWeight = FontWeight.Bold)
        }
        Column(
            Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 4.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            Section("Look") {
                Text("Map and screens", color = c.textMuted, fontSize = 14.sp)
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    for ((t, label) in listOf(ThemeChoice.Auto to "Auto", ThemeChoice.Day to "Day", ThemeChoice.Night to "Night")) {
                        val on = v.theme == t
                        Box(
                            Modifier.weight(1f).heightIn(min = 48.dp)
                                .background(if (on) c.brand else c.ground, RoundedCornerShape(12.dp))
                                .border(1.dp, if (on) c.brand else c.surfaceLine, RoundedCornerShape(12.dp))
                                .clickable { onChange { it.copy(theme = t) } },
                            contentAlignment = Alignment.Center,
                        ) { Text(label, color = if (on) c.onBrand else c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold) }
                    }
                }
                Text("Auto follows the phone's dark mode.", color = c.textMuted, fontSize = 13.sp)
            }
            Section("Voice") {
                Toggle("Spoken directions", v.voice) { on -> onChange { it.copy(voice = on) } }
            }
            Section("Routes") {
                Toggle("Avoid motorways", v.avoidMotorways) { on -> onChange { it.copy(avoidMotorways = on) } }
                Toggle("Avoid tolls", v.avoidTolls) { on -> onChange { it.copy(avoidTolls = on) } }
                Toggle("Avoid ferries", v.avoidFerries) { on -> onChange { it.copy(avoidFerries = on) } }
            }
            Section("Places") {
                SavedLine("Home", v.home?.let { "${it.name}${if (it.area.isNotEmpty()) ", " + it.area else ""}" }) { onChange { it.copy(home = null) } }
                SavedLine("Work", v.work?.let { "${it.name}${if (it.area.isNotEmpty()) ", " + it.area else ""}" }) { onChange { it.copy(work = null) } }
                if (v.recents.isNotEmpty()) {
                    TextButton(onClick = { onChange { it.copy(recents = emptyList()) } }) { Text("Clear recent places", color = c.route) }
                }
            }
            offlineCard()
            mapsCard()
            gpsCard()
            Section("About") {
                Text("DriveMate ${Engine.version}. Our own GPS, routing, guidance and map, offline.", color = c.text, fontSize = 14.sp)
                Text(
                    "Map data © OpenStreetMap contributors. Contains OS data © Crown copyright and database right.",
                    color = c.textMuted, fontSize = 13.sp,
                )
            }
        }
    }
}

@Composable
private fun Section(title: String, content: @Composable () -> Unit) {
    val c = LocalDmColors.current
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text(title, color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        content()
    }
}

@Composable
private fun Toggle(label: String, on: Boolean, onToggle: (Boolean) -> Unit) {
    val c = LocalDmColors.current
    Row(
        Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable { onToggle(!on) },
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Text(label, color = c.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
        Switch(checked = on, onCheckedChange = onToggle, colors = SwitchDefaults.colors(checkedTrackColor = c.brand))
    }
}

@Composable
private fun SavedLine(label: String, value: String?, onClear: () -> Unit) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(label, color = c.text, fontSize = 16.sp, fontWeight = FontWeight.SemiBold)
            Text(value ?: "Not set (set it from Home)", color = c.textMuted, fontSize = 14.sp)
        }
        if (value != null) TextButton(onClick = onClear) { Text("Clear", color = c.route) }
    }
}
