package com.drivemate.app.data

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.provider.ContactsContract.CommonDataKinds.StructuredPostal
import androidx.core.content.ContextCompat
import com.drivemate.app.engine.Search
import com.drivemate.app.online.OnlinePlace
import com.drivemate.app.ui.isHouse
import com.drivemate.app.ui.near

/** One address of somebody in the phone's contacts. [kind]: "Home", "Work" or the word the driver gave it. */
data class Contact(val name: String, val kind: String, val address: String, val street: String = "", val town: String = "", val postcode: String = "") {
    /** The address on one line. */
    val line: String get() = address.split('\n', ',').map { it.trim() }.filter { it.isNotEmpty() }.joinToString(", ")
}

/**
 * The people in the phone's contacts who have an address. Read each time search is opened, and only when the driver has allowed it:
 * DriveMate keeps no copy. The one that is chosen becomes a recent place, like any other.
 */
class Contacts(private val context: Context) {
    val allowed: Boolean get() = ContextCompat.checkSelfPermission(context, Manifest.permission.READ_CONTACTS) == PackageManager.PERMISSION_GRANTED

    /** Call off the main thread. */
    fun read(): List<Contact> = if (!allowed) emptyList() else runCatching {
        val out = LinkedHashSet<Contact>()
        val columns = arrayOf(
            StructuredPostal.DISPLAY_NAME_PRIMARY, StructuredPostal.TYPE, StructuredPostal.LABEL, StructuredPostal.FORMATTED_ADDRESS,
            StructuredPostal.STREET, StructuredPostal.CITY, StructuredPostal.POSTCODE,
        )
        context.contentResolver.query(StructuredPostal.CONTENT_URI, columns, null, null, StructuredPostal.DISPLAY_NAME_PRIMARY)?.use { c ->
            while (c.moveToNext()) {
                fun text(i: Int) = c.getString(i)?.trim().orEmpty()
                if (text(0).isEmpty() || text(3).isEmpty()) continue
                val kind = StructuredPostal.getTypeLabel(context.resources, c.getInt(1), text(2)).toString()
                out += Contact(text(0), kind, text(3), text(4), text(5), text(6))
            }
        }
        out.toList()
    }.getOrDefault(emptyList())

    companion object {
        private val POSTCODE = Regex("""\b([A-Z]{1,2}\d[A-Z\d]?)\s*(\d[A-Z]{2})\b""", RegexOption.IGNORE_CASE)
        private val HOUSE = Regex("""^(\d+[a-zA-Z]?(?:[-/]\d+[a-zA-Z]?)?)\s+(\S.*)$""")
        private val BREAKS = Regex("""[^\p{L}\p{N}']+""")

        private fun words(s: String) = s.lowercase().split(BREAKS).filter { it.isNotEmpty() }

        /** Those whose name has every word typed, or its beginning; then those whose address has. */
        fun matching(all: List<Contact>, typed: String, most: Int = 6): List<Contact> {
            val want = words(typed)
            if (want.isEmpty()) return emptyList()
            fun fits(s: String) = words(s).let { parts -> want.all { w -> parts.any { if (w[0].isDigit()) it == w else it.startsWith(w) } } }
            val named = all.filter { fits(it.name) }
            return (named + all.filter { it !in named && fits(it.name + " " + it.address) }).take(most)
        }

        fun postcode(c: Contact): String =
            (POSTCODE.find(c.postcode) ?: POSTCODE.find(c.address))?.let { "${it.groupValues[1]} ${it.groupValues[2]}".uppercase() }.orEmpty()

        /**
         * Where [c] lives: the house, else the street by its postcode, else the postcode; and the place says when it is not the house.
         * Null when the map does not know it: a street name alone is not enough, as there are hundreds of High Streets. [online] is given the
         * address and never the name, and only when the house is not found offline. Call off the main thread.
         */
        fun locate(c: Contact, search: (String, Double?, Double?) -> List<Search.Result>, online: (String, Double?, Double?) -> List<OnlinePlace>): SavedPlace? {
            val code = postcode(c)
            val at = if (code.isEmpty()) null else search(code, null, null).firstOrNull { it.kind == Search.Kind.Postcode && it.name.equals(code, ignoreCase = true) }
            // "Flat 2, 12 High Street" and a house with a name above its street: the line that starts with a number is the one.
            val lines = (c.street.ifEmpty { c.address }).split('\n', ',').map { it.trim() }.filter { it.isNotEmpty() }
            val numbered = lines.firstNotNullOfOrNull { HOUSE.matchEntire(it) }
            val number = numbered?.groupValues?.get(1)
            val street = numbered?.groupValues?.get(2) ?: lines.lastOrNull { it != c.town && !POSTCODE.containsMatchIn(it) }
            fun place(lat: Double, lon: Double, only: String = "") = SavedPlace(c.name, if (only.isEmpty()) c.line else "$only · ${c.line}", lat, lon)

            val town = c.town.trim()
            fun here(r: Search.Result) = if (at != null) near(at.lat, at.lon, r.lat, r.lon) < 700 else town.isNotEmpty() && r.area.contains(town, ignoreCase = true)
            fun sameStreet(name: String) = street != null && words(name).firstOrNull { !it[0].isDigit() } == words(street).firstOrNull { !it[0].isDigit() }
            // By its postcode the town is not needed; without one the town must be there, or it could be anywhere.
            fun find(what: String): List<Search.Result> = when {
                at != null -> search(what, at.lat, at.lon)
                town.isNotEmpty() -> search("$what $town", null, null)
                else -> emptyList()
            }.filter { here(it) && sameStreet(it.name) }

            if (number != null && street != null)
                find("$number $street").firstOrNull { it.kind == Search.Kind.Address && isHouse(it.name, number) }?.let { return place(it.lat, it.lon) }
            val more = if (number == null) emptyList() else runCatching { online(c.line, at?.lat, at?.lon) }.getOrDefault(emptyList())
            more.firstOrNull { o ->
                isHouse(o.name, number.orEmpty()) &&
                    (if (at != null) near(at.lat, at.lon, o.lat, o.lon) < 700 else town.isNotEmpty() && o.area.contains(town, ignoreCase = true))
            }?.let { return place(it.lat, it.lon) }
            // A postcode is a handful of doors, a street can be a mile long.
            if (at != null) return place(at.lat, at.lon, "Postcode only")
            return if (street == null) null else find(street).firstOrNull { it.kind == Search.Kind.Street }?.let { place(it.lat, it.lon, "Street only") }
        }
    }
}
