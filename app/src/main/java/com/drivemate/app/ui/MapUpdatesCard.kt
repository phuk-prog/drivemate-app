package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.update.MapUpdates
import com.drivemate.app.update.size
import java.time.LocalDate
import java.time.format.DateTimeFormatter
import java.util.Locale

/** How new the maps are, and a button to look now. Small updates come by themselves on Wi-Fi. */
@Composable
fun MapUpdatesCard(ui: MapUpdates.Ui, mapDate: String, onCheck: () -> Unit, onWhole: () -> Unit, previousDate: String = "", onBack: () -> Unit = {}) {
    val c = LocalDmColors.current
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text("Map updates", color = c.text, fontSize = 20.sp, fontWeight = FontWeight.Bold)
        val line = when {
            ui.doing.isNotEmpty() -> ui.doing + (ui.fraction?.let { " · ${(it * 100).toInt()}%" } ?: "…")
            ui.askBytes > 0 -> "A newer map is ready. This one is a full download of ${size(ui.askBytes)}. After it, updates are small."
            ui.problem != null -> ui.problem
            daysOld(ui.newest) > STALE_DAYS -> "The newest map there is dates from ${day(ui.newest)}. The weekly updates seem to have stopped; your map still works."
            mapDate.isNotEmpty() -> "Your roads are from ${day(mapDate)}." +
                if (ui.fetchedBytes > 0) " Updated with ${size(ui.fetchedBytes)}." else if (ui.checkedMs > 0) " Up to date." else ""
            else -> "Small updates come by themselves on Wi-Fi while the app is open, never during a drive."
        }
        Text(line, color = if (ui.problem != null && ui.doing.isEmpty()) c.trafficSlow else c.textMuted, fontSize = 14.sp)
        ui.fraction?.takeIf { ui.doing.isNotEmpty() }?.let {
            LinearProgressIndicator(progress = { it }, modifier = Modifier.fillMaxWidth().semantics { contentDescription = "Map update progress" },
                color = c.route, trackColor = c.surfaceLine)
        }
        if (ui.doing.isEmpty()) {
            val ask = ui.askBytes > 0
            Button(
                onClick = if (ask) onWhole else onCheck, modifier = Modifier.heightIn(min = 48.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand),
            ) { Text(if (ask) "Download ${size(ui.askBytes)}" else "Check for updates") }
            if (previousDate.isNotEmpty()) TextButton(onClick = onBack, modifier = Modifier.heightIn(min = 48.dp)) {
                Text("Something wrong? Go back to the map of ${day(previousDate)}", color = c.route, fontSize = 15.sp)
            }
        }
    }
}

private const val STALE_DAYS = 14L

/** Days since [date], 0 when it is not known. */
private fun daysOld(date: String): Long =
    runCatching { java.time.temporal.ChronoUnit.DAYS.between(LocalDate.parse(date.take(10)), LocalDate.now()) }.getOrDefault(0)

private fun day(date: String): String =
    runCatching { LocalDate.parse(date.take(10)).format(DateTimeFormatter.ofPattern("d MMMM yyyy", Locale.UK)) }.getOrDefault(date)
