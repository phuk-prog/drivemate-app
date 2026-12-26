package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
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
import com.drivemate.app.data.MapMistakes
import com.drivemate.app.ui.theme.LocalDmColors

/**
 * "The map is wrong here": one tap on what is wrong saves the place. [road] is where the car is, null with no GPS yet;
 * nothing can be tapped while it moves.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun MapMistakesCard(road: String?, moving: Boolean, saved: Int, onSave: (String) -> Unit, onUndo: () -> Unit, onSend: () -> Unit, onClear: () -> Unit) {
    val c = LocalDmColors.current
    var last by remember { mutableStateOf<String?>(null) }
    var armed by remember { mutableStateOf(false) }
    Column(
        Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Text("Something wrong on the map?", color = c.text, fontSize = 20.sp, fontWeight = FontWeight.Bold)
        Text(
            when {
                road == null -> "Waiting for your location."
                moving -> "Stop somewhere safe first."
                road.isBlank() -> "Tap what is wrong right here. The place is saved on this phone."
                else -> "Tap what is wrong here on $road. The place is saved on this phone."
            },
            color = c.textMuted, fontSize = 14.sp,
        )
        if (road != null && !moving) FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            for (kind in MapMistakes.KINDS) Box(
                Modifier.heightIn(min = 48.dp).border(1.dp, c.surfaceLine, RoundedCornerShape(12.dp))
                    .clickable { onSave(kind); last = kind }.padding(horizontal = 14.dp),
                contentAlignment = Alignment.Center,
            ) { Text(kind, color = c.text, fontSize = 15.sp) }
        }
        last?.let {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text("Saved: $it.", color = c.text, fontSize = 15.sp, modifier = Modifier.weight(1f))
                TextButton(onClick = { onUndo(); last = null }) { Text("Undo", color = c.route) }
            }
        }
        if (saved > 0) {
            Text("$saved saved. Sending shares each place and time with whoever you choose.", color = c.textMuted, fontSize = 14.sp)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
                Button(onClick = onSend, modifier = Modifier.heightIn(min = 48.dp),
                    colors = ButtonDefaults.buttonColors(containerColor = c.action, contentColor = c.onAction)) { Text("Send") }
                TextButton(onClick = { if (armed) { onClear(); last = null }; armed = !armed }) { Text(if (armed) "Tap again to clear" else "Clear", color = c.route) }
            }
        }
    }
}
