package com.drivemate.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Search
import com.drivemate.app.ui.theme.LocalDmColors
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/**
 * Typed search, offline: places, streets, postcodes. Results update as you
 * type, nearest first. [title]: "Where to?", or "Set Home" when choosing Home.
 */
@Composable
fun SearchScreen(
    title: String,
    recents: List<SavedPlace>,
    search: (String) -> List<Search.Result>,
    online: ((String) -> List<com.drivemate.app.online.OnlinePlace>)? = null,
    onBack: () -> Unit,
    onPick: (SavedPlace) -> Unit,
) {
    val c = LocalDmColors.current
    var text by remember { mutableStateOf("") }
    var results by remember { mutableStateOf<List<Search.Result>>(emptyList()) }
    var onlineResults by remember { mutableStateOf<List<com.drivemate.app.online.OnlinePlace>>(emptyList()) }
    val focus = remember { FocusRequester() }
    LaunchedEffect(Unit) { focus.requestFocus() }
    LaunchedEffect(text) {
        delay(120) // wait for a pause in typing
        results = if (text.trim().length < 2) emptyList() else withContext(Dispatchers.Default) { search(text) }
        // Online too (with a key), after a longer pause so each keystroke is not a request.
        onlineResults = emptyList()
        if (online != null && text.trim().length >= 3) {
            delay(450)
            val found = withContext(Dispatchers.IO) { online(text) }
            onlineResults = found.filter { o -> results.none { near(it.lat, it.lon, o.lat, o.lon) < 150 && it.name.equals(o.name, true) } }
        }
    }
    Column(Modifier.fillMaxSize().background(c.ground).safeDrawingPadding()) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            RoundButton(Glyph.Back, "Back", onClick = onBack)
            OutlinedTextField(
                value = text, onValueChange = { text = it }, singleLine = true,
                placeholder = { Text(title) },
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                modifier = Modifier.weight(1f).focusRequester(focus),
                shape = RoundedCornerShape(28.dp),
                colors = OutlinedTextFieldDefaults.colors(
                    focusedTextColor = c.text, unfocusedTextColor = c.text,
                    focusedContainerColor = c.surface, unfocusedContainerColor = c.surface,
                    focusedBorderColor = c.route, unfocusedBorderColor = c.surfaceLine, cursorColor = c.route,
                ),
            )
        }
        LazyColumn(Modifier.fillMaxSize()) {
            if (text.trim().length < 2) {
                items(recents) { p -> PlaceRow(Glyph.Clock, p.name, p.area) { onPick(p) } }
            } else {
                if (results.isEmpty() && onlineResults.isEmpty()) {
                    item {
                        Text(
                            "Nothing found offline. Try a postcode, a street and town (\"high street bath\"), or a town.",
                            color = c.textMuted, fontSize = 15.sp, modifier = Modifier.padding(20.dp),
                        )
                    }
                }
                items(results) { r ->
                    val area = when (r.kind) {
                        Search.Kind.Postcode -> "Postcode"
                        else -> r.area
                    }
                    PlaceRow(
                        Glyph.Pin,
                        r.name, area, if (r.distanceM >= 0) distanceText(r.distanceM) else "",
                    ) { onPick(SavedPlace(r.name, r.area, r.lat, r.lon)) }
                }
                if (onlineResults.isNotEmpty()) {
                    item {
                        Text(
                            "Online (${onlineResults.first().source})", color = c.textMuted, fontSize = 13.sp, fontWeight = FontWeight.SemiBold,
                            modifier = Modifier.padding(start = 16.dp, top = 12.dp, bottom = 4.dp),
                        )
                    }
                    items(onlineResults) { o ->
                        PlaceRow(Glyph.Pin, o.name, o.area, if (o.distanceM >= 0) distanceText(o.distanceM) else "") {
                            onPick(SavedPlace(o.name, o.area, o.lat, o.lon))
                        }
                    }
                }
            }
        }
    }
}
