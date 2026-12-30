package com.drivemate.app.data

import java.io.File

/**
 * Turns the driver has made on several days, so that less need be said there ("Say less on roads I know"). Only when the driver wants it, on
 * this phone only. A turn is a number made from the two roads it joins: no place, no time and no name is kept, only the days it was made.
 */
class KnownTurns(private val file: File) {
    private val days = LinkedHashMap<Double, Set<Long>>()
    private var read = false

    private fun load() {
        if (read) return
        read = true
        if (file.exists()) runCatching {
            for (l in file.readLines()) l.split(' ').let { p -> p[0].toLongOrNull()?.let { k -> days[k.toDouble()] = p.drop(1).mapNotNull { it.toLongOrNull() }.toSet() } }
        }
    }

    /** Those made on [ENOUGH] different days. */
    @Synchronized
    fun known(): Set<Double> { load(); return days.filterValues { it.size >= ENOUGH }.keys.toSet() }

    /** One was made on this day. Kept at [save]. */
    @Synchronized
    fun made(turn: Double, day: Long) {
        if (turn <= 0) return
        load()
        val was = days.remove(turn).orEmpty() // and to the end: those not made for longest go first
        days[turn] = (was + day).sortedDescending().take(ENOUGH).toSet()
        while (days.size > MOST) days.remove(days.keys.first())
    }

    @Synchronized
    fun save() {
        if (!read) return
        runCatching {
            val next = File(file.path + ".new")
            next.writeText(days.entries.joinToString("") { (k, d) -> "${k.toLong()} ${d.joinToString(" ")}\n" })
            next.renameTo(file)
        }
    }

    @Synchronized
    fun forget() { read = true; days.clear(); file.delete() }

    companion object {
        const val ENOUGH = 3
        private const val MOST = 5_000
    }
}
