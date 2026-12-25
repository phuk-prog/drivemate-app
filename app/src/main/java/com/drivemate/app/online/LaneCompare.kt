package com.drivemate.app.online

import kotlin.math.cos
import kotlin.math.hypot

/**
 * TomTom's lanes marked against real junctions read from street photos, beside DriveMate's marks for the same ones.
 * A test, run only when asked for. Only the marks are kept, never TomTom's lanes: they do not go into our map.
 * Same rules as tools/guidance/tomtom_lanes.py.
 */
class LaneCompare(text: String) {
    enum class Mark(val label: String) { Right("right"), Wrong("wrong lanes"), Missing("missing"), NotNeeded("shown, not needed") }

    class Junction(
        val n: Int, val road: String, val stay: Boolean, val total: Int?, val use: String, val need: String,
        val ours: Mark, val lat: Double, val lon: Double, val path: DoubleArray,
    )

    val junctions: List<Junction> = text.lineSequence().filter { it.isNotBlank() && it[0] != '#' }.map { l ->
        val f = l.split('\t')
        Junction(
            f[0].toInt(), f[1], f[2] == "stay", f[3].toIntOrNull(), f[4], f[5], Mark.entries.first { it.label == f[6] },
            f[7].toDouble(), f[8].toDouble(), f[9].split(';').flatMap { p -> p.split(',').map(String::toDouble) }.toDoubleArray(),
        )
    }.toList()

    /** Marks each junction with [ask]'s lanes; [step] is told how many are done. */
    suspend fun run(ask: suspend (DoubleArray) -> RoadFacts, step: (Int) -> Unit = {}): String {
        val theirs = ArrayList<Pair<Junction, Mark>>()
        var failed = 0
        var lanesSeen = 0
        for ((k, j) in junctions.withIndex()) {
            val f = try {
                ask(j.path)
            } catch (e: Http.Refused) {
                // This one road could not be followed; anything else is about the key.
                if (e.code != 400 && e.code != 404) throw e
                null
            } catch (_: org.json.JSONException) {
                null
            }
            if (f == null) ++failed else {
                if (f.lanes.isNotEmpty()) ++lanesSeen
                theirs += j to mark(j, f)
            }
            step(k + 1)
        }
        if (lanesSeen == 0) return "TomTom gave no lanes at any of the ${theirs.size} junctions it answered for" +
            (if (failed > 0) ", and no answer for $failed" else "") + ". This key probably does not include them: ask TomTom to add lane guidance to it."
        return report(theirs, failed)
    }

    private fun report(theirs: List<Pair<Junction, Mark>>, failed: Int): String {
        fun line(name: String, m: List<Mark>) = "$name: " + Mark.entries.joinToString(", ") { k -> "${m.count { it == k }} ${k.label}" }
        val differ = theirs.filter { (j, m) -> j.ours != m }
        return buildString {
            appendLine("${theirs.size} real junctions" + if (failed > 0) " ($failed more had no answer)" else "")
            appendLine(line("DriveMate", theirs.map { it.first.ours }))
            appendLine(line("TomTom", theirs.map { it.second }))
            if (differ.isNotEmpty()) append("Different at: " + differ.joinToString("; ") { (j, m) -> "${j.n} ${j.road} (DriveMate ${j.ours.label}, TomTom ${m.label})" })
        }.trim()
    }

    companion object {
        /** The mark for [f]'s lanes at junction [j]. */
        internal fun mark(j: Junction, f: RoadFacts): Mark {
            val n = f.points.size / 2
            val at = DoubleArray(n)
            for (i in 1 until n) at[i] = at[i - 1] + metres(f.points[2 * i - 2], f.points[2 * i - 1], f.points[2 * i], f.points[2 * i + 1])
            val here = at[(0 until n).minBy { metres(f.points[2 * it], f.points[2 * it + 1], j.lat, j.lon) }]
            fun gap(p: RoadFacts.Piece) = maxOf(at[p.start] - here, here - at[p.end], 0.0)
            // Lanes with nothing to choose, or none to follow, are not shown to a driver.
            val shown = f.lanes.filter { p -> val l = p.lanes.split('|'); l.any { '*' in it } && l.any { '*' !in it } }
            val near = shown.filter { gap(it) < if (j.stay) 250.0 else 40.0 }
            if (near.isEmpty()) return if (j.need == "yes") Mark.Missing else Mark.Right
            if (j.need == "no") return Mark.NotNeeded
            // The photos are up to 120 m before the junction, where a lane may still open.
            val before = shown.filter { at[it.start] < here && at[it.end] >= here - 120 }
            return if (j.use == "?" || (near + before).any { p -> fits(j, p.lanes.split('|').map { '*' in it }) }) Mark.Right else Mark.Wrong
        }

        private fun fits(j: Junction, on: List<Boolean>): Boolean {
            val m = j.use.trimStart('N', 'L', 'R').toInt()
            val want = on.indices.map { i ->
                when (j.use[0]) { 'L' -> i < m; 'N' -> i >= m; else -> i >= on.size - m }
            }
            return on == want && m < on.size && (j.total == null || j.total == on.size)
        }

        private fun metres(la: Double, lo: Double, la2: Double, lo2: Double) =
            hypot((la2 - la) * 111_195.0, (lo2 - lo) * 111_195.0 * cos(Math.toRadians(la)))
    }
}
