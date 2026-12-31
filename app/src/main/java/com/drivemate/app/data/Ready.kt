package com.drivemate.app.data

import com.drivemate.app.engine.Planner
import java.time.LocalDate
import java.time.temporal.ChronoUnit

/** "Before you go": only what needs doing or knowing before this drive. An empty list is a drive with nothing to see to, and no card. */
object Ready {
    /** [weight]: 0 stop and think, 1 do it now, 2 good to know. */
    data class Item(val text: String, val weight: Int)

    fun items(
        o: Planner.Option, seconds: Double, today: LocalDate, /** The date of the roads on the phone, as in "2026-12-29". */ mapDate: String,
        /** The phone's own battery, 0 to 100, or -1; and whether it is being charged. */ phonePct: Int, plugged: Boolean,
        /** What an electric car's range says, when it is too short. */ range: String? = null,
        weather: List<String> = emptyList(), breaks: Boolean = true, dataReady: Boolean = true,
        /** Charges from an earlier drive that no notification could tell of. */ owed: List<String> = emptyList(),
    ): List<Item> = buildList {
        if (o.closed) add(Item("Part of this way is closed now, and no other was found", 0))
        for (l in o.limits.filter { !it.endsThere }.take(2)) add(Item("${l.text} on this way", 0))
        if (!dataReady) add(Item("The limits for your vehicle cannot be looked up now. Go by the signs", 0))
        for (x in o.charges.filter { it.banned }) add(Item(x.text, 0))
        range?.let { add(Item(it, 1)) }
        val hours = seconds / 3600
        if (phonePct in 0..100 && !plugged && phonePct < (15 + hours * 25).coerceAtMost(60.0)) add(Item("The phone is at $phonePct%. Plug it in for this drive", 1))
        for (x in owed.take(3)) add(Item(x, 1))
        val pay = o.charges.filter { !it.banned }
        if (pay.isNotEmpty()) add(Item("To pay: " + pay.joinToString(", ") { it.text }, 1))
        for (w in weather.take(2)) add(Item(w, 1))
        mapDays(mapDate, today)?.takeIf { it > OLD_DAYS }?.let { add(Item("The roads on this phone are ${it / 30} months old. Get the newest on Wi-Fi", 2)) }
        if (breaks && hours > 2.25) add(Item("Over two hours of driving: plan a stop on the way", 2))
    }.sortedBy { it.weight }

    /** How old the roads on the phone are; null: not known. */
    fun mapDays(date: String, today: LocalDate = LocalDate.now()): Int? {
        val d = date.filter { it.isDigit() }.take(8)
        if (d.length < 8) return null
        return runCatching { ChronoUnit.DAYS.between(LocalDate.of(d.take(4).toInt(), d.substring(4, 6).toInt(), d.substring(6, 8).toInt()), today).toInt() }.getOrNull()
    }

    /** Half a year: by then limits on some roads have changed. */
    const val OLD_DAYS = 180
}
