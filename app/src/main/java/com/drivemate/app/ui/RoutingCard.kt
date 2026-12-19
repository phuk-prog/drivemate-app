package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.engine.Engine
import com.drivemate.app.routing.CoreDownloader
import com.drivemate.app.routing.RoutingController
import com.drivemate.app.ui.theme.LocalDmColors
import kotlin.math.roundToInt

private fun duration(minutes: Double): String {
    val m = minutes.roundToInt()
    return if (m < 60) "$m min" else "${m / 60} h ${"%02d".format(m % 60)}"
}

/** Step 3 test: download the UK routing core, then plan real routes offline. */
@Composable
fun RoutingCard(
    state: CoreDownloader.State,
    planned: RoutingController.Planned?,
    places: List<RoutingController.Place>,
    onDownload: (allowMobileData: Boolean) -> Unit,
    onPlan: (RoutingController.Place) -> Unit,
    canDrive: Boolean = false,
    driveError: String? = null,
    onDrive: (RoutingController.Place) -> Unit = {},
) {
    val c = LocalDmColors.current
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(c.surface, RoundedCornerShape(16.dp))
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text("ROUTING (OFFLINE)", color = c.textMuted, fontSize = 13.sp, fontWeight = FontWeight.Bold)
        val primary = ButtonDefaults.buttonColors(containerColor = c.brand, contentColor = c.onBrand)
        when (state) {
            CoreDownloader.State.NotInstalled, is CoreDownloader.State.Failed -> {
                if (state is CoreDownloader.State.Failed) Text(state.message, color = c.trafficSlow, fontSize = 15.sp)
                Text("UK routing data: ${CoreDownloader.DOWNLOAD_BYTES / 1_000_000} MB download, 2.3 GB on the phone.", color = c.text, fontSize = 15.sp)
                Button(onClick = { onDownload(false) }, colors = primary, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text(if (state is CoreDownloader.State.Failed) "Try again (Wi-Fi)" else "Download on Wi-Fi", fontWeight = FontWeight.Bold)
                }
            }
            is CoreDownloader.State.WaitingForWifi -> {
                Text("Waiting for Wi-Fi.", color = c.text, fontSize = 15.sp)
                Button(onClick = { onDownload(false) }, colors = primary, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text("Try Wi-Fi again", fontWeight = FontWeight.Bold)
                }
                OutlinedButton(onClick = { onDownload(true) }, modifier = Modifier.heightIn(min = 48.dp)) {
                    Text("Use mobile data (${state.bytes / 1_000_000} MB)", color = c.text)
                }
            }
            is CoreDownloader.State.Downloading -> {
                val f = if (state.total > 0) state.done.toFloat() / state.total else 0f
                Text("Downloading… ${(f * 100).roundToInt()}% of ${state.total / 1_000_000} MB. Keep DriveMate open.", color = c.text, fontSize = 15.sp)
                LinearProgressIndicator(progress = { f }, modifier = Modifier.fillMaxWidth(), color = c.route, trackColor = c.surfaceLine)
            }
            CoreDownloader.State.Checking -> Text("Checking the download…", color = c.text, fontSize = 15.sp)
            is CoreDownloader.State.Ready -> {
                Text("UK routing ready. Plan a test route:", color = c.ok, fontSize = 15.sp)
                FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    places.forEach { p ->
                        OutlinedButton(onClick = { onPlan(p) }, modifier = Modifier.heightIn(min = 48.dp)) {
                            Text(p.name, color = c.text, fontSize = 14.sp)
                        }
                    }
                }
                planned?.let { r ->
                    if (r.error != null) {
                        Text("${r.to.name}: ${r.error}", color = c.trafficSlow, fontSize = 15.sp)
                    } else {
                        val d = Engine.displayDistance(r.miles * 1609.344)
                        Text("${r.to.name}: ${d.value} ${d.unit}, ${duration(r.minutes)}", color = c.text, fontSize = 20.sp, fontWeight = FontWeight.Bold)
                        Text(
                            "From ${r.fromName} · ${r.alternatives} other route${if (r.alternatives == 1) "" else "s"} · planned in ${r.planMs.roundToInt()} ms",
                            color = c.textMuted, fontSize = 13.sp,
                        )
                        if (canDrive) {
                            Button(onClick = { onDrive(r.to) }, colors = primary, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp)) {
                                Text("Drive there", fontWeight = FontWeight.Bold, fontSize = 18.sp)
                            }
                        } else {
                            Text("Driving needs a GPS fix: go outside first.", color = c.textMuted, fontSize = 13.sp)
                        }
                        driveError?.let { Text(it, color = c.trafficSlow, fontSize = 14.sp) }
                    }
                }
            }
        }
    }
}
