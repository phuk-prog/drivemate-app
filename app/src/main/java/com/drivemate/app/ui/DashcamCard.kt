package com.drivemate.app.ui

import android.widget.MediaController
import android.widget.VideoView
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import com.drivemate.app.dashcam.DashcamFiles
import com.drivemate.app.data.Settings
import com.drivemate.app.ui.theme.Brand
import com.drivemate.app.ui.theme.LocalDmColors
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/**
 * The dashcam's own settings. [onTurnOn] and [onSound] ask Android for the camera and the microphone; [refused]: Android said no.
 */
@Composable
fun DashcamCard(v: Settings.Values, onChange: ((Settings.Values) -> Settings.Values) -> Unit, refused: Boolean, onTurnOn: () -> Unit, onSound: () -> Unit, onVideos: () -> Unit) {
    val c = LocalDmColors.current
    var explain by remember { mutableStateOf(false) }
    if (explain) AlertDialog(
        onDismissRequest = { explain = false },
        title = { Text("Before you turn it on") },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Text("What: the back camera films the road while you are being guided. No sound, unless you turn that on as well.")
                Text("Where: only on this phone, inside DriveMate. Nothing is uploaded. Old video is overwritten; what you keep stays until you delete it. Removing the app removes it all.")
                Text("Your view: fix the phone where it does not block your view of the road, and do not hold it while driving.")
                Text("Other people: faces and number plates will be in it. Share a video only when there is a good reason, and tell passengers if sound is on.")
                Text("It uses battery and makes the phone warmer. If the phone gets hot, low or full, filming stops and directions go on.")
            }
        },
        confirmButton = { TextButton(onClick = { explain = false; onTurnOn() }) { Text("Turn on") } },
        dismissButton = { TextButton(onClick = { explain = false }) { Text("Not now") } },
    )
    Column(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Box(Modifier.size(32.dp).background(Brand.Sapphire, RoundedCornerShape(8.dp)), contentAlignment = Alignment.Center) { GlyphIcon(Glyph.Film, Color.White, 20.dp) }
            Text("Dashcam", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold)
        }
        Switched("Film the road while driving", v.dashcam) { on -> if (on) explain = true else onChange { it.copy(dashcam = false) } }
        if (refused) Text("Android has not allowed it. You can allow the camera and the microphone in the phone's own settings, under Apps, DriveMate.", color = c.text, fontSize = 14.sp)
        if (v.dashcam) {
            Text("Starts when DriveMate is on the phone's screen during a drive. The film button on the driving screen keeps about the last two minutes.", color = c.textMuted, fontSize = 15.sp)
            Text("Space it may use", color = c.text, fontSize = 16.sp)
            Choice(SIZES.map { it to "$it GB, about ${it * 1000 / 60 / 5 * 5} minutes" }, v.dashcamGb) { g -> onChange { it.copy(dashcamGb = g) } }
            Text("Videos you keep count too. When it is full the oldest video is overwritten, never one you kept.", color = c.textMuted, fontSize = 15.sp)
            Switched("Keep video after a hard knock", v.dashcamKnock) { on -> onChange { it.copy(dashcamKnock = on) } }
            Text("Keeps about the last two minutes by itself. Nobody is called or told.", color = c.textMuted, fontSize = 15.sp)
            Switched("Record sound as well", v.dashcamSound) { on -> if (on) onSound() else onChange { it.copy(dashcamSound = false) } }
            Text("Everyone in the car will be heard. Voice commands may not work while it records sound.", color = c.textMuted, fontSize = 15.sp)
        } else Text("Off. Films the road in a loop, on this phone only, so you can keep the last minutes if something happens.", color = c.textMuted, fontSize = 15.sp)
        TextButton(onClick = onVideos) { Text("Look at videos", color = c.route, fontSize = 16.sp) }
    }
}

/** Gigabytes to pick from. */
private val SIZES = listOf(1, 2, 5, 10)

@Composable
private fun Switched(label: String, on: Boolean, onToggle: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().heightIn(min = 48.dp).clickable { onToggle(!on) }, verticalAlignment = Alignment.CenterVertically) {
        Text(label, color = LocalDmColors.current.text, fontSize = 16.sp, modifier = Modifier.weight(1f))
        DmSwitch(on, onToggle)
    }
}

/** The videos on this phone: watch, keep, share or delete them. */
@Composable
fun DashcamScreen(files: DashcamFiles, onShare: (File) -> Unit, onBack: () -> Unit) {
    val c = LocalDmColors.current
    val scope = rememberCoroutineScope()
    var kept by remember { mutableStateOf<List<DashcamFiles.Piece>?>(null) }
    var loop by remember { mutableStateOf(emptyList<DashcamFiles.Piece>()) }
    var watching by remember { mutableStateOf<DashcamFiles.Piece?>(null) }
    var sure by remember { mutableStateOf<DashcamFiles.Piece?>(null) }
    var clear by remember { mutableStateOf(false) }
    var changes by remember { mutableIntStateOf(0) }
    LaunchedEffect(changes) {
        loop = withContext(Dispatchers.IO) { files.pieces(false) }
        kept = withContext(Dispatchers.IO) { files.pieces(true) }
    }
    fun act(what: () -> Unit) { scope.launch { withContext(Dispatchers.IO) { what() }; changes++ } }
    val w = watching
    BackHandler(enabled = w != null) { watching = null }
    sure?.let { p ->
        AlertDialog(
            onDismissRequest = { sure = null },
            title = { Text("Delete this video?") }, text = { Text("${day(p)}. It cannot be brought back.") },
            confirmButton = { TextButton(onClick = { sure = null; watching = null; act { p.file.delete() } }) { Text("Delete") } },
            dismissButton = { TextButton(onClick = { sure = null }) { Text("Cancel") } },
        )
    }
    if (clear) AlertDialog(
        onDismissRequest = { clear = false },
        title = { Text("Delete all that is not kept?") }, text = { Text("The videos you kept stay. The others cannot be brought back.") },
        confirmButton = { TextButton(onClick = { clear = false; act { files.clearLoop() } }) { Text("Delete") } },
        dismissButton = { TextButton(onClick = { clear = false }) { Text("Cancel") } },
    )
    Column(Modifier.fillMaxSize().background(c.ground).safeDrawingPadding().padding(12.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            RoundButton(Glyph.Back, "Back", onClick = { if (watching != null) watching = null else onBack() })
            Text(w?.let(::day) ?: "Dashcam videos", color = c.text, fontSize = 22.sp, fontWeight = FontWeight.Bold)
        }
        if (w != null) {
            Player(w.file, Modifier.weight(1f).fillMaxWidth())
            return@Column
        }
        val row: @Composable (DashcamFiles.Piece) -> Unit = { p ->
            PieceRow(p, onWatch = { watching = p }, onKeep = { act { files.keep(p) } }, onShare = { onShare(p.file) }, onDelete = { sure = p })
        }
        val safe = kept ?: return@Column
        LazyColumn(verticalArrangement = Arrangement.spacedBy(8.dp)) {
            item { Text(if (safe.isEmpty()) "Kept: none yet" else "Kept", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold) }
            items(safe, key = { "k" + it.file.name }) { row(it) }
            item {
                Row(Modifier.fillMaxWidth().heightIn(min = 48.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text(if (loop.isEmpty()) "Not kept: none" else "Not kept, will be overwritten", color = c.text, fontSize = 18.sp, fontWeight = FontWeight.Bold, modifier = Modifier.weight(1f))
                    if (loop.isNotEmpty()) TextButton(onClick = { clear = true }) { Text("Delete all", color = c.route) }
                }
            }
            items(loop, key = { "l" + it.file.name }) { row(it) }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PieceRow(p: DashcamFiles.Piece, onWatch: () -> Unit, onKeep: () -> Unit, onShare: () -> Unit, onDelete: () -> Unit) {
    val c = LocalDmColors.current
    Column(Modifier.fillMaxWidth().background(c.surface, RoundedCornerShape(16.dp)).padding(start = 16.dp, end = 8.dp, top = 12.dp, bottom = 4.dp)) {
        Text(day(p), color = c.text, fontSize = 17.sp, fontWeight = FontWeight.SemiBold)
        Text("${maxOf(1, (p.toMs - p.fromMs) / 1000)} seconds · ${maxOf(1, p.file.length() / 1_000_000)} MB", color = c.textMuted, fontSize = 14.sp)
        FlowRow {
            TextButton(onClick = onWatch) { Text("Watch", color = c.route) }
            if (!p.kept) TextButton(onClick = onKeep) { Text("Keep", color = c.route) }
            TextButton(onClick = onShare) { Text("Share", color = c.route) }
            TextButton(onClick = onDelete) { Text("Delete", color = c.route) }
        }
    }
}

/** Plays it here, so that no other app has to be given the file. */
@Composable
private fun Player(file: File, modifier: Modifier) {
    var broken by remember(file) { mutableStateOf(false) }
    if (broken) Text("This video cannot be played.", color = LocalDmColors.current.text, fontSize = 16.sp)
    else AndroidView(
        modifier = modifier,
        factory = { ctx ->
            VideoView(ctx).apply {
                setMediaController(MediaController(ctx).also { it.setAnchorView(this) })
                setOnErrorListener { _, _, _ -> broken = true; true }
                setVideoPath(file.path)
                start()
            }
        },
        onRelease = { it.stopPlayback() },
    )
}

private fun day(p: DashcamFiles.Piece): String = SimpleDateFormat("EEE d MMM, HH:mm:ss", Locale.UK).format(Date(p.fromMs))
