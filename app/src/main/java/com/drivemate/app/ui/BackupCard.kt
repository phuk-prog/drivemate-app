package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.ui.theme.LocalDmColors

/** Settings and places in a file, and back from one: for a new phone. [said]: what came of the last try. */
@Composable
fun BackupCard(said: String, onSave: () -> Unit, onBring: () -> Unit) {
    val c = LocalDmColors.current
    Column(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text("Move to another phone", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        Text("Your settings, Home, Work, saved places, routes and planned drives in one file. Your online keys are never in it. The file says where you live, so keep it to yourself.", color = c.textMuted, fontSize = 14.sp)
        TextButton(onClick = onSave) { Text("Save a backup file", color = c.route, fontSize = 16.sp) }
        TextButton(onClick = onBring) { Text("Bring back a backup file", color = c.route, fontSize = 16.sp) }
        if (said.isNotEmpty()) Text(said, color = c.text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    }
}
