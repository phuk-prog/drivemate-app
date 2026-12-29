package com.drivemate.app.data

import android.content.Intent
import android.net.Uri

/** "Take me there", from another app or from the assistant: a spot, or words to look for. */
data class NavAsk(val place: SavedPlace?, val words: String) {
    companion object {
        const val NAVIGATE = "androidx.car.app.action.NAVIGATE"
        private val SPOT = Regex("^\\s*(-?\\d{1,3}(?:\\.\\d+)?)\\s*,\\s*(-?\\d{1,3}(?:\\.\\d+)?)\\s*(?:\\((.*)\\))?\\s*$")

        /** Null: it is no such request. It can come from anybody, so only a place or a few words are taken from it, and nothing starts by itself. */
        fun read(i: Intent?): NavAsk? {
            if (i == null || i.action != Intent.ACTION_VIEW && i.action != NAVIGATE) return null
            val u = i.data ?: return null
            if (u.scheme != "geo" && u.scheme != "google.navigation") return null
            // geo:51.5,-0.1 · geo:0,0?q=51.5,-0.1(Name) · geo:0,0?q=10 High Street, Wells · google.navigation:q=...
            val whole = u.toString().substringAfter(':').take(2_000)
            val plain = whole.substringBefore('?').substringBefore(';')
            val query = if (u.scheme == "geo") whole.substringAfter('?', "") else whole.removePrefix("//?").removePrefix("?")
            val q = query.split('&').firstOrNull { it.startsWith("q=") }?.removePrefix("q=")?.let { Uri.decode(it.replace('+', ' ')) }?.trim().orEmpty()
            spot(q)?.let { return NavAsk(it, "") }
            if (q.isNotEmpty()) return NavAsk(null, q.replace(Regex("\\s+"), " ").take(120))
            return if (u.scheme == "geo") spot(Uri.decode(plain))?.let { NavAsk(it, "") } else null
        }

        private fun spot(text: String): SavedPlace? {
            val g = SPOT.matchEntire(text)?.groupValues ?: return null
            val lat = g[1].toDoubleOrNull() ?: return null
            val lon = g[2].toDoubleOrNull() ?: return null
            if (lat !in -90.0..90.0 || lon !in -180.0..180.0 || lat == 0.0 && lon == 0.0) return null
            return SavedPlace(g[3].trim().take(120).ifBlank { "Chosen place" }, "", lat, lon)
        }
    }
}
