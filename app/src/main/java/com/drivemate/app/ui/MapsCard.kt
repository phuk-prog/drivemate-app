package com.drivemate.app.ui

import androidx.compose.foundation.layout.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.drivemate.app.map.MapPacks
import com.drivemate.app.map.MapSurface
import com.drivemate.app.ui.theme.LocalDmColors
import kotlinx.coroutines.launch

@Composable
fun MapsCard(packs: MapPacks,lat: Double?,lon: Double?) {
    val state by packs.state.collectAsState()
    val scope=rememberCoroutineScope()
    val colors=LocalDmColors.current
    Column(verticalArrangement=Arrangement.spacedBy(8.dp)) {
        Text("Offline maps",fontWeight=FontWeight.Bold,color=colors.text)
        MapSurface(packs,lat,lon,modifier=Modifier.fillMaxWidth().height(260.dp))
        Text(state.message,color=colors.textMuted)
        val nearby=packs.nearby(lat,lon)
        if(nearby.isNotEmpty()) Text("Regions near your location: ${nearby.joinToString { it.name }}",color=colors.textMuted)
        MapPacks.packs.sortedBy {if(it in nearby) 0 else 1}.forEach { p ->
            OutlinedButton(onClick={scope.launch { packs.download(p) }},enabled=!state.downloading&&p.id !in state.installed,
                           modifier=Modifier.fillMaxWidth()) {
                Text(if(p.id in state.installed) "${p.name} · ready offline" else "Download ${p.name} · ${p.bytes/1_000_000} MB")
            }
        }
        Text("Downloads use Wi-Fi. Map data: December 2026. Routing data is downloaded separately.",color=colors.textMuted)
    }
}
