package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.PastTrip
import com.drivemate.app.data.PlannedDrive
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.data.SavedRoute
import com.drivemate.app.data.TripBook
import com.drivemate.app.ui.theme.LocalDmColors
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale

private val DAY = DateTimeFormatter.ofPattern("EEE d MMM, HH:mm", Locale.UK)

private fun dayText(ms: Long): String = DAY.withZone(ZoneId.systemDefault()).format(Instant.ofEpochMilli(ms))

/** Drives for later, ways that were kept, and, if the driver wants it, where the last drives went. */
@Composable
fun TripsScreen(
    all: TripBook.All, onOpen: (SavedRoute) -> Unit, onDropPlan: (PlannedDrive) -> Unit, onCalendar: (PlannedDrive) -> Unit, onDropRoute: (SavedRoute) -> Unit,
    onShare: (SavedRoute) -> Unit, onGpx: (SavedRoute) -> Unit, onImport: () -> Unit,
    keepPast: Boolean, onKeepPast: (Boolean) -> Unit, onForgetPast: () -> Unit, onGo: (SavedPlace) -> Unit, onBack: () -> Unit,
    /** How the last drives went, in lines; and whether that is kept. */
    record: List<String> = emptyList(), keepRecord: Boolean = false, onKeepRecord: (Boolean) -> Unit = {}, onForgetRecord: () -> Unit = {},
) {
    val c = LocalDmColors.current
    Column(Modifier.fillMaxSize().background(c.ground).windowInsetsPadding(WindowInsets.safeDrawing).padding(horizontal = 16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(Modifier.fillMaxWidth().padding(top = 10.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            RoundButton(Glyph.Back, "Back", 48.dp, onClick = onBack)
            Text("Trips", color = c.text, fontSize = 24.sp, fontWeight = FontWeight.Bold)
        }
        Column(Modifier.weight(1f).verticalScroll(rememberScrollState()).padding(bottom = 24.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Head("Planned")
            if (all.planned.isEmpty()) Note("Look up a route, open Options and choose Plan this drive for later.")
            for (p in all.planned) Card("Leave ${dayText(p.leaveMs)}", p.route.name + (p.arriveMs?.let { ", there by ${dayText(it).substringAfter(", ")}" } ?: ""), { onOpen(p.route) }) {
                TextButton(onClick = { onCalendar(p) }) { Text("Add to calendar", color = c.route) }
                TextButton(onClick = { onDropPlan(p) }) { Text("Delete", color = c.alarm) }
            }
            Head("Saved routes")
            if (all.routes.isEmpty()) Note("Look up a route, open Options and choose Save this route.")
            for (r in all.routes) Card(r.name, (r.from?.let { "From ${it.name}" } ?: "From where you are") + when (r.stops.size) { 0 -> ""; 1 -> ", 1 stop"; else -> ", ${r.stops.size} stops" }, { onOpen(r) }) {
                TextButton(onClick = { onShare(r) }) { Text("Send", color = c.route) }
                TextButton(onClick = { onGpx(r) }) { Text("GPX file", color = c.route) }
                TextButton(onClick = { onDropRoute(r) }) { Text("Delete", color = c.alarm) }
            }
            TextButton(onClick = onImport) { Text("Open a GPX file", color = c.route, fontSize = 16.sp, fontWeight = FontWeight.SemiBold) }
            Note("DriveMate goes to the file's places by roads of its own choosing, so the way can differ from the file.")
            Head("How you drive")
            Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable { onKeepRecord(!keepRecord) }, verticalAlignment = Alignment.CenterVertically) {
                Text("Keep a driving record", color = c.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
                DmSwitch(keepRecord, null)
            }
            for (l in record) Text(l, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
            Note(if (record.isEmpty()) "Miles, time, how much of it over the limit, and hard braking. No places. On this phone only." else "The last thirty days, by the GPS and the limits on our map. No places. On this phone only.")
            if (record.isNotEmpty()) TextButton(onClick = onForgetRecord) { Text("Forget the record", color = c.alarm) }
            Head("Past drives")
            Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable { onKeepPast(!keepPast) }, verticalAlignment = Alignment.CenterVertically) {
                Text("Remember where I drove", color = c.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
                DmSwitch(keepPast, null)
            }
            Note("The place, the day and how long it took, on this phone only. With it, Home offers where you usually go at this time.")
            for (t in all.past) Past(t) { onGo(t.to) }
            if (all.past.isNotEmpty()) TextButton(onClick = onForgetPast) { Text("Forget them all", color = c.alarm) }
        }
    }
}

@Composable
private fun Head(text: String) = Text(text, color = LocalDmColors.current.text, fontSize = 18.sp, fontWeight = FontWeight.Bold, modifier = Modifier.padding(top = 10.dp))

@Composable
private fun Note(text: String) = Text(text, color = LocalDmColors.current.textMuted, fontSize = 14.sp)

@Composable
private fun Card(title: String, under: String, onOpen: () -> Unit, keys: @Composable () -> Unit) {
    val c = LocalDmColors.current
    val shape = RoundedCornerShape(16.dp)
    Column(Modifier.fillMaxWidth().clip(shape).background(c.surface).border(1.dp, c.surfaceLine, shape).clickable(onClick = onOpen).padding(start = 14.dp, end = 14.dp, top = 12.dp, bottom = 2.dp)) {
        Text(title, color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis)
        Text(under, color = c.textMuted, fontSize = 14.sp, maxLines = 2, overflow = TextOverflow.Ellipsis)
        Row { keys() }
    }
}

@Composable
private fun Past(t: PastTrip, onGo: () -> Unit) {
    val c = LocalDmColors.current
    Row(Modifier.fillMaxWidth().heightIn(min = 52.dp).clickable(onClick = onGo), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        GlyphIcon(Glyph.Clock, c.textMuted, 22.dp)
        Column(Modifier.weight(1f)) {
            Text(t.to.name, color = c.text, fontSize = 16.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            Text("${dayText(t.atMs)} · " + (if (t.arrived) "there after " else "ended after ") + "${t.minutes} min", color = c.textMuted, fontSize = 15.sp)
        }
    }
}
