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
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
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
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.drivemate.app.data.Contact
import com.drivemate.app.data.Contacts
import com.drivemate.app.data.SavedPlace
import com.drivemate.app.engine.Search
import com.drivemate.app.ui.theme.LocalDmColors
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/** A house number typed first ("12", "12a", "12-14"), then the street. */
private val HOUSE = Regex("""^\s*(\d+[a-zA-Z]?(?:[-/]\d+[a-zA-Z]?)?)(?:\s*,\s*|\s+)(\S.*)$""")

/** True when [name] is number [number] itself: "12 High Street", never "120 High Street" or "12a High Street". */
internal fun isHouse(name: String, number: String): Boolean =
    HOUSE.matchEntire(name)?.groupValues?.get(1).equals(number, ignoreCase = true)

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
    /** What to look for to begin with: what the driver said. */
    start: String = "",
    /** The phone's contacts who have an address. */
    contacts: List<Contact> = emptyList(),
    /** Where a contact lives, or null when the map does not know (called off the main thread). */
    locate: (Contact) -> SavedPlace? = { null },
    /** Asks to read the contacts; null when that is allowed already. */
    onAllowContacts: (() -> Unit)? = null,
) {
    val c = LocalDmColors.current
    var text by remember { mutableStateOf(start) }
    // The last answer stays up until the next one is ready, so the list never blinks empty between key presses.
    var results by remember { mutableStateOf<List<Search.Result>>(emptyList()) }
    // False until there is an answer to show: "nothing found" is only said once a search has been made.
    var answered by remember { mutableStateOf(false) }
    var onlineResults by remember { mutableStateOf<List<com.drivemate.app.online.OnlinePlace>>(emptyList()) }
    val house = remember(text) { HOUSE.matchEntire(text) }
    val number = house?.groupValues?.get(1)
    val street = house?.groupValues?.get(2)
    val focus = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current
    val list = rememberLazyListState()
    val people = remember(text, contacts) { if (text.trim().length < 2) emptyList() else Contacts.matching(contacts, text) }
    var wanted by remember { mutableStateOf<Contact?>(null) } // being looked up on the map
    var unknown by remember(text) { mutableStateOf<Contact?>(null) } // not on the map
    LaunchedEffect(wanted) {
        val who = wanted ?: return@LaunchedEffect
        val place = withContext(Dispatchers.IO) { runCatching { locate(who) }.getOrNull() }
        wanted = null
        if (place != null) onPick(place) else unknown = who
    }
    LaunchedEffect(Unit) { focus.requestFocus() }
    // Each key press cancels the search before it, so an old answer can never land on top of a newer one.
    LaunchedEffect(text) {
        if (text.trim().length < 2) {
            answered = false
            results = emptyList()
            onlineResults = emptyList()
            return@LaunchedEffect
        }
        delay(120) // wait for a pause in typing
        val found = withContext(Dispatchers.Default) {
            val exact = search(text)
            if (street.isNullOrBlank()) exact else (exact + search(street).filter { it.kind != Search.Kind.Address }).distinctBy { Triple(it.name, it.lat, it.lon) }
        }
        results = found
        onlineResults = emptyList()
        answered = true
        list.requestScrollToItem(0) // the best answer is at the top, wherever the last list was left
        // Online too (with a key), after a longer pause so each keystroke is not a request.
        if (online != null && text.trim().length >= 3) {
            delay(450)
            // Whatever goes wrong online, the offline answers stay.
            val more = withContext(Dispatchers.IO) { runCatching { online(text) }.getOrDefault(emptyList()) }
            onlineResults = more.filter { o -> found.none { near(it.lat, it.lon, o.lat, o.lon) < 150 && it.name.equals(o.name, true) } }
        }
    }
    Column(Modifier.fillMaxSize().background(c.ground).safeDrawingPadding()) {
        Row(Modifier.padding(12.dp), verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            RoundButton(Glyph.Back, "Back", onClick = onBack)
            OutlinedTextField(
                value = text, onValueChange = { text = it }, singleLine = true,
                placeholder = { Text(title) },
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                // Results are up already: Search puts the keyboard away to show them, which matters most sideways.
                keyboardActions = KeyboardActions(onSearch = { keyboard?.hide() }),
                trailingIcon = if (text.isEmpty()) null else {
                    { RoundButton(Glyph.Close, "Clear", 48.dp) { text = ""; focus.requestFocus(); keyboard?.show() } }
                },
                modifier = Modifier.weight(1f).focusRequester(focus),
                shape = RoundedCornerShape(28.dp),
                colors = OutlinedTextFieldDefaults.colors(
                    focusedTextColor = c.text, unfocusedTextColor = c.text,
                    focusedContainerColor = c.surface, unfocusedContainerColor = c.surface,
                    focusedBorderColor = c.route, unfocusedBorderColor = c.surfaceLine, cursorColor = c.route,
                ),
            )
        }
        LazyColumn(Modifier.fillMaxSize(), state = list) {
            if (text.trim().length < 2) {
                if (onAllowContacts != null) item {
                    PlaceRow(Glyph.Person, "Search your contacts", "Find people by name and drive to their address. Contacts are not copied or kept.", onClick = onAllowContacts)
                }
                items(recents) { p -> PlaceRow(Glyph.Clock, p.name, p.area) { onPick(p) } }
            } else {
                // With a house number: the house itself first (used before, then offline, then online), then the rest.
                val saved = if (number == null) emptyList() else recents.filter { it.name.startsWith(text.trim(), ignoreCase = true) }
                val houses = if (number == null) emptyList() else results.filter { r ->
                    r.kind == Search.Kind.Address && isHouse(r.name, number) && saved.none { it.samePlace(SavedPlace(r.name, r.area, r.lat, r.lon)) }
                }
                val onlineHouses = if (number == null || houses.isNotEmpty()) emptyList() else onlineResults.filter { isHouse(it.name, number) }
                items(people) { p ->
                    val state = when (p) {
                        wanted -> "Looking for the address…"
                        unknown -> "This address is not on the map. Check that the contact has a postcode."
                        else -> listOf(p.kind, p.line).filter { it.isNotEmpty() }.joinToString(" · ")
                    }
                    PlaceRow(Glyph.Person, p.name, state) { if (wanted == null) { unknown = null; wanted = p } }
                }
                items(saved) { p -> PlaceRow(Glyph.Clock, p.name, p.area) { onPick(p) } }
                items(houses) { r ->
                    PlaceRow(Glyph.Pin, r.name, r.area, if (r.distanceM >= 0) distanceText(r.distanceM) else "") {
                        onPick(SavedPlace(r.name, r.area, r.lat, r.lon))
                    }
                }
                items(onlineHouses) { p ->
                    PlaceRow(Glyph.Pin, p.name, p.area) { onPick(SavedPlace(p.name, p.area, p.lat, p.lon)) }
                }
                if (number != null && saved.isEmpty() && houses.isEmpty() && onlineHouses.isEmpty() && results.any { it.kind == Search.Kind.Street }) {
                    item {
                        Text("Number $number not found, only the street. Check the house number, or choose the street to go there.",
                            color = c.textMuted, fontSize = 15.sp, modifier = Modifier.padding(16.dp))
                    }
                }
                if (answered && results.isEmpty() && onlineResults.isEmpty() && saved.isEmpty() && people.isEmpty()) {
                    item {
                        Text(
                            "Nothing found offline. Try a postcode, a street and town (\"high street bath\"), or a town.",
                            color = c.textMuted, fontSize = 15.sp, modifier = Modifier.padding(20.dp),
                        )
                    }
                }
                val rest = if (number == null) results else results.filterNot { r ->
                    r.kind == Search.Kind.Address && isHouse(r.name, number)
                }
                items(rest) { r ->
                    val area = when (r.kind) {
                        Search.Kind.Postcode -> "Postcode"
                        Search.Kind.Street -> if (number != null) listOf("Street only", r.area).filter { it.isNotEmpty() }.joinToString(" · ") else r.area
                        else -> r.area
                    }
                    PlaceRow(
                        Glyph.Pin,
                        r.name, area, if (r.distanceM >= 0) distanceText(r.distanceM) else "",
                    ) { onPick(SavedPlace(r.name, r.area, r.lat, r.lon)) }
                }
                val other = onlineResults - onlineHouses.toSet()
                if (other.isNotEmpty()) {
                    item {
                        Text(
                            "Online (${onlineResults.first().source})", color = c.textMuted, fontSize = 15.sp, fontWeight = FontWeight.SemiBold,
                            modifier = Modifier.padding(start = 16.dp, top = 12.dp, bottom = 4.dp),
                        )
                    }
                    items(other) { o ->
                        PlaceRow(Glyph.Pin, o.name, o.area, if (o.distanceM >= 0) distanceText(o.distanceM) else "") {
                            onPick(SavedPlace(o.name, o.area, o.lat, o.lon))
                        }
                    }
                }
            }
        }
    }
}
