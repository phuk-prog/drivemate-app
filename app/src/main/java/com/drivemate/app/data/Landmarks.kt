package com.drivemate.app.data

import com.drivemate.app.engine.Search

/**
 * What nobody can mistake beside the road, for "After the petrol station, turn left": traffic lights and level crossings come first, and the
 * engine knows those itself (landmarks.cpp); then only these two. A pub, a shop or a fire station has to be known to be recognised. It is told by what it is and never by its name or brand:
 * not everybody knows those (Peter, 29 December 2026). The engine picks which of them, if any, is right for a turn.
 */
enum class Landmark(val kind: String, val words: String) {
    Petrol("Petrol station", "petrol station"), Church("Church", "church");

    companion object {
        /** How far round a turn to look: also for a second one of its kind, which would make it unclear. */
        const val ROUND_M = 330.0
        val kinds = entries.map { it.kind }
        val spoken = entries.map { it.words }

        // The map has every place of worship as the same kind: only one whose own name says that it is a church is called one.
        private val CHURCH = Regex("\\b(church|chapel|cathedral|abbey|minster|priory)\\b", RegexOption.IGNORE_CASE)

        /** The kind's number, a place of worship that may not be a church as -1: nothing is said of it. */
        private fun of(kind: Landmark, name: String) = if (kind == Church && !CHURCH.containsMatchIn(name)) -1 else kind.ordinal

        /** For each turn (its place): kind, latitude and longitude of what is near it, one after the other. */
        fun near(turns: List<Pair<Double, Double>>, look: (kinds: List<String>, lat: Double, lon: Double, radiusM: Double, most: Int) -> List<Search.Result>): DoubleArray {
            val seen = HashSet<Triple<Int, Double, Double>>()
            for ((lat, lon) in turns) for (l in entries) for (r in look(listOf(l.kind), lat, lon, ROUND_M, 8)) {
                val k = of(l, r.name)
                if (k >= 0) seen += Triple(k, r.lat, r.lon)
            }
            return seen.flatMap { listOf(it.first.toDouble(), it.second, it.third) }.toDoubleArray()
        }
    }
}
