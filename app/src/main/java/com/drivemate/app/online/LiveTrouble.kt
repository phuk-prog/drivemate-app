package com.drivemate.app.online

import com.drivemate.app.online.TrafficLayer.Box

/**
 * What is wrong on the roads of a trip: crashes, closures, queues, roadworks, a piece of the trip at a time.
 * News about an area replaces what was known there. Old news is dropped rather than trusted.
 * Use from one thread at a time, off the main thread.
 */
class LiveTrouble(private val now: () -> Long, private val fetch: (Box) -> List<OnlineIncident>?) {
    private class Kept(val incident: OnlineIncident, val at: Long)

    private var kept = emptyList<Kept>()
    private var wholeAt = Long.MIN_VALUE / 2

    /** Asks about the first part of [route], and about all of it when [whole] or when that was a while ago. Null when there was no answer. */
    @Synchronized
    fun refresh(route: DoubleArray, whole: Boolean = false): List<OnlineIncident>? {
        val all = whole || now() - wholeAt > WHOLE_MS
        val boxes = TrafficLayer.tripBoxes(route).let { if (all) it else it.take(1) }
        var answered = 0
        for (b in boxes) {
            val news = fetch(b) ?: break // no signal: the rest would fail too
            ++answered
            kept = kept.filterNot { k -> k.incident.points[0] in b.south..b.north && k.incident.points[1] in b.west..b.east } +
                news.map { Kept(it, now()) }
        }
        if (all && answered == boxes.size) wholeAt = now()
        return if (answered == 0) null else current()
    }

    /** What is known now. */
    @Synchronized
    fun current(): List<OnlineIncident> {
        kept = kept.filter { now() - it.at < OLD_MS }
        return kept.map { it.incident }
    }

    @Synchronized
    fun clear() {
        kept = emptyList()
        wholeAt = Long.MIN_VALUE / 2
    }

    companion object {
        const val WHOLE_MS = 15 * 60_000L
        const val OLD_MS = 25 * 60_000L
    }
}
