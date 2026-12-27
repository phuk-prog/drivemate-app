package com.drivemate.app.ui

import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.ui.theme.LocalDmColors
import com.drivemate.app.voice.Music

/** What is playing, and its buttons, in one low line over the trip bar. A tap on the name folds it away to a small round note. */
@Composable
fun MusicStrip(t: Music.Track, onPrevious: () -> Unit, onToggle: () -> Unit, onNext: () -> Unit, onSwitch: () -> Unit = {}) {
    val c = LocalDmColors.current
    var folded by rememberSaveable { mutableStateOf(false) }
    if (folded) {
        Box(
            Modifier.size(52.dp).clip(CircleShape).background(c.surface).border(1.dp, c.surfaceLine, CircleShape)
                .clickable { folded = false }.semantics { contentDescription = "Show music" },
            contentAlignment = Alignment.Center,
        ) { GlyphIcon(Glyph.Note, c.text, 24.dp) }
        return
    }
    Row(
        Modifier.fillMaxWidth().height(52.dp).clip(RoundedCornerShape(18.dp)).background(c.surface).border(1.dp, c.surfaceLine, RoundedCornerShape(18.dp)).padding(horizontal = 6.dp),
        verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        val art = remember(t.art) { t.art?.asImageBitmap() }
        Box(
            Modifier.size(48.dp).then(if (t.other != null) Modifier.clickable(onClick = onSwitch).semantics { contentDescription = "Change to ${t.other}" } else Modifier),
            contentAlignment = Alignment.Center,
        ) {
            if (art != null) Image(art, null, Modifier.size(40.dp).clip(RoundedCornerShape(10.dp)))
            else Box(Modifier.size(40.dp).clip(RoundedCornerShape(10.dp)).background(c.ground), contentAlignment = Alignment.Center) { GlyphIcon(Glyph.Note, c.textMuted, 22.dp) }
        }
        Column(Modifier.weight(1f).clickable { folded = true }.semantics { contentDescription = "Hide music" }) {
            Text(t.title, color = c.text, fontSize = 15.sp, lineHeight = 18.sp, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
            // With more than one app to choose from, which one this is.
            val under = if (t.other != null) listOf(t.app, t.artist).filter { it.isNotBlank() }.joinToString(" · ") else t.artist
            if (under.isNotBlank()) Text(under, color = c.textMuted, fontSize = 13.sp, lineHeight = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        if (t.canPrevious) MusicButton(Glyph.Previous, "Previous track", onPrevious)
        MusicButton(if (t.playing) Glyph.Pause else Glyph.Play, if (t.playing) "Pause music" else "Play music", onToggle)
        if (t.canNext) MusicButton(Glyph.Next, "Next track", onNext)
    }
}

@Composable
private fun MusicButton(g: Glyph, what: String, onClick: () -> Unit) {
    Box(
        Modifier.size(52.dp).clip(CircleShape).clickable(onClick = onClick).semantics { contentDescription = what }, contentAlignment = Alignment.Center,
    ) { GlyphIcon(g, LocalDmColors.current.text, 24.dp) }
}
