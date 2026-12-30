package com.drivemate.app

// What the app says about times and places, in words.

/** The next time a clock shows [at]. */
internal fun nextAt(at: java.time.LocalTime, now: java.time.LocalDateTime = java.time.LocalDateTime.now()): java.time.LocalDateTime =
    now.toLocalDate().atTime(at).let { if (it.isAfter(now)) it else it.plusDays(1) }

internal fun leaveWords(leave: java.time.LocalDateTime?, at: java.time.LocalTime): String {
    val said = java.time.format.DateTimeFormatter.ofPattern("HH:mm")
    if (leave == null) return "There is not enough time left to be there at ${at.format(said)}."
    val day = if (leave.toLocalDate() == java.time.LocalDate.now()) "" else " tomorrow"
    return "Leave by ${leave.format(said)}$day, by the usual traffic at that time. Give yourself some more."
}

/** When one is there, setting off at [leave] and on the way for [seconds]. */
internal fun arriveWords(leave: java.time.LocalDateTime, seconds: Double?): String {
    if (seconds == null) return "It could not be worked out."
    val there = leave.plusSeconds(seconds.toLong())
    val days = java.time.temporal.ChronoUnit.DAYS.between(java.time.LocalDate.now(), there.toLocalDate())
    val day = if (days == 0L) "" else if (days == 1L) " tomorrow" else " in $days days"
    return "There at about ${there.format(java.time.format.DateTimeFormatter.ofPattern("HH:mm"))}$day: ${com.drivemate.app.ui.durationText(seconds)}, by the usual traffic at that time."
}

/** "Left 2 h ago, to within 10 yds". */
internal fun pinWords(p: com.drivemate.app.data.CarPin, now: Long = System.currentTimeMillis()): String {
    val min = ((now - p.atMs) / 60_000).coerceAtLeast(0)
    val ago = if (min < 1) "just now" else if (min < 60) "$min min ago" else "${min / 60} h ago"
    return "left $ago" + if (p.accuracyM >= 5) ", to within ${com.drivemate.app.ui.distanceText(p.accuracyM)}" else ""
}

internal const val WAITING = "Finding your position. Go near a window, or turn on Wi-Fi."

/** What the position is worth while the satellites have not been found; empty when they have, or when nothing is known. */
internal fun roughWords(s: com.drivemate.app.location.GpsSource.State): String = when {
    s.estimate != null -> ""
    s.rough == null -> ""
    s.rough.old -> "From where you last were. Finding GPS…"
    else -> "From about where you are. Finding GPS…"
}
