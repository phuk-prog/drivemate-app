package com.drivemate.app.data

import java.time.DayOfWeek
import java.time.Instant
import java.time.LocalDateTime
import java.time.ZoneId
import kotlin.math.abs

/** Where the driver usually goes at this time of the week, from the past drives kept on this phone. Nothing without them, and nothing when it is not clear. */
object UsualDrive {
    private const val WITHIN_MIN = 50
    private const val WEEKS = 8L
    private const val LEAST = 3

    /** One place, driven to at least three times about now on such days, and on more than half of the drives at that time. */
    fun now(past: List<PastTrip>, at: LocalDateTime = LocalDateTime.now(), zone: ZoneId = ZoneId.systemDefault()): SavedPlace? {
        val since = at.minusWeeks(WEEKS)
        val like = past.filter { t ->
            val left = Instant.ofEpochMilli(t.atMs).atZone(zone).toLocalDateTime().minusMinutes(t.minutes.toLong())
            val apart = abs(left.hour * 60 + left.minute - at.hour * 60 - at.minute).let { minOf(it, 1440 - it) }
            t.arrived && left > since && weekend(left) == weekend(at) && apart <= WITHIN_MIN
        }
        val best = like.groupBy { t -> like.first { it.to.samePlace(t.to) }.to }.maxByOrNull { it.value.size } ?: return null
        return best.key.takeIf { best.value.size >= LEAST && 2 * best.value.size > like.size }
    }

    private fun weekend(t: LocalDateTime) = t.dayOfWeek >= DayOfWeek.SATURDAY
}
