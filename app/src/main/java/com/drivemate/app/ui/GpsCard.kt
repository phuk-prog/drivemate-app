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
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.MPH_PER_MPS
import com.drivemate.app.location.GpsSource
import com.drivemate.app.location.SignalSource
import com.drivemate.app.ui.theme.LocalDmColors
import kotlin.math.roundToInt


private fun compass(deg: Double): String {
    val names = listOf("N", "NE", "E", "SE", "S", "SW", "W", "NW")
    return names[(((deg % 360) + 360) % 360 / 45.0).roundToInt() % 8]
}

/** What the phone's satellite signals offer, and what is made of them. */
internal fun signalWords(s: SignalSource.Signals): String = if (!s.twoBands) "One band (L1) · GPS used as usual" else "Two bands (L1, L5) · " + when (s.raw) {
    SignalSource.Raw.NotOffered -> "no raw signals on this phone"
    SignalSource.Raw.Refused -> "the phone refused raw signals"
    SignalSource.Raw.NoHelp -> "raw signals add nothing here"
    SignalSource.Raw.NotDriving -> "reflections checked while driving"
    SignalSource.Raw.Resting -> "reflection check off to save power"
    SignalSource.Raw.Waiting -> "waiting for raw signals"
    SignalSource.Raw.On, SignalSource.Raw.Full ->
        (if (s.doubt) "reflections likely, fixes count for less" else "checking for reflections") + if (s.raw == SignalSource.Raw.Full) " (full tracking)" else ""
}

/** Live check of DriveMate's own GPS: raw phone fix vs the engine's filtered estimate. */
@Composable
fun GpsCard(state: GpsSource.State, hasPermission: Boolean, onAllow: () -> Unit) {
    val c = LocalDmColors.current
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(c.surface, RoundedCornerShape(16.dp))
            .padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text("GPS", color = c.textMuted, fontSize = 15.sp, fontWeight = FontWeight.Bold)
        if (!hasPermission) {
            Text("DriveMate needs your location to navigate. It stays on this phone.", color = c.text, fontSize = 15.sp)
            Button(
                onClick = onAllow,
                modifier = Modifier.heightIn(min = 48.dp),
                colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction),
            ) { Text("Allow location", fontWeight = FontWeight.Bold) }
            return@Column
        }
        val e = state.estimate
        if (e == null) {
            Text("Finding satellites… (${state.satellitesUsed} of ${state.satellitesSeen} in use)", color = c.text, fontSize = 16.sp)
            Text("Go outside or near a window for the first fix.", color = c.textMuted, fontSize = 14.sp)
            state.rough?.let { Text(if (it.old) "Until then: where you last were" else "Until then: from Wi-Fi and masts, within ${it.place.accuracyM.roundToInt()} m", color = c.textMuted, fontSize = 14.sp) }
            state.signals?.let { Text(signalWords(it), color = c.textMuted, fontSize = 15.sp) }
            return@Column
        }
        Row(verticalAlignment = Alignment.Bottom, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            Text("${(e.speedMps * MPH_PER_MPS).roundToInt()}", color = c.text, fontSize = 44.sp, fontWeight = FontWeight.Bold)
            Text("mph  ${compass(e.headingDeg)}", color = c.textMuted, fontSize = 18.sp, modifier = Modifier.padding(bottom = 6.dp))
        }
        val status = if (e.coasting) {
            "No signal for ${state.secondsSinceFix?.roundToInt() ?: 0} s, estimating (±${e.accuracyM.roundToInt()} m)"
        } else {
            "Filtered ±${e.accuracyM.roundToInt()} m · phone said ±${state.rawAccuracyM?.roundToInt() ?: "?"} m"
        }
        if (e.track.words.isNotEmpty()) Text(e.track.words, color = c.text, fontSize = 15.sp)
        // A receiver that sends nonsense is not the same as one that sends nothing.
        if (e.acceptedAgeS > 2 && e.receivedAgeS + 2 < e.acceptedAgeS)
            Text("The phone sends positions, but none has made sense for ${e.acceptedAgeS.roundToInt()} s", color = c.caution, fontSize = 14.sp)
        Text(status, color = if (e.coasting) c.caution else c.ok, fontSize = 15.sp)
        Text(
            "${state.satellitesUsed} of ${state.satellitesSeen} satellites · %.5f, %.5f".format(e.lat, e.lon),
            color = c.textMuted, fontSize = 15.sp,
        )
        state.signals?.let { Text(signalWords(it), color = c.textMuted, fontSize = 15.sp) }
    }
}
