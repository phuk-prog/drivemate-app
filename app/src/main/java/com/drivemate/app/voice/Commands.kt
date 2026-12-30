package com.drivemate.app.voice

/** What a driver can ask for by voice. Understood from the words alone, on the phone. */
sealed interface Command {
    data object GoHome : Command
    data object GoToWork : Command
    data object FindFuel : Command
    data object FindCheapFuel : Command
    data object FindFood : Command
    data object NextServices : Command
    data object WhatLimit : Command
    /** Somewhere by its name: to go there, or to stop there on the way. */
    data class GoTo(val name: String) : Command
    data class StopAt(val name: String) : Command
    data object FindParking : Command
    data object FindCharging : Command
    /** The road ahead is blocked; how much of it. */
    data class AvoidAhead(val metres: Double) : Command
    data object Pothole : Command
    data object Mark : Command
    /** Something on the road, by the name its button has ([com.drivemate.app.ui.ReportPage]). */
    data class Report(val kind: String) : Command
    /** "The limit here is 40": what the driver has seen on a sign. */
    data class LimitIs(val mph: Int) : Command
    data object Why : Command
    data object Repeat : Command
    data object Mute : Command
    data object Unmute : Command
    data object HowLong : Command
    data object EndDrive : Command
    data object Yes : Command
    data object No : Command
}

object Commands {
    /**
     * The one thing asked for in [text], or null when it is not clear: then nothing is done. Two different commands in one
     * sentence are not clear either. "Don't" and "not" turn a command off, never on.
     */
    fun parse(text: String): Command? {
        val t = " " + text.lowercase().replace("'", "").replace("’", "").replace(Regex("[^a-z0-9 ]"), " ").replace(Regex(" +"), " ").trim() + " "
        if (t.isBlank()) return null
        fun has(vararg w: String) = w.any { " $it " in t }
        if (has("dont", "do not", "never", "not")) return if (has("no", "dont")) Command.No.takeIf { t.trim().split(' ').size <= 2 } else null
        val found = linkedSetOf<Command>()
        if (has("home") && has("go", "take", "drive", "navigate", "head", "get", "home please")) found += Command.GoHome
        if (has("work") && has("go", "take", "drive", "navigate", "head", "get")) found += Command.GoToWork
        val find = has("find", "where", "nearest", "need", "show", "look", "search", "any", "get")
        if (has("petrol", "fuel", "diesel", "petrol station", "garage") && (find || has("cheap", "cheapest", "cheaper") || t.trim().split(' ').size <= 2)) found += if (has("cheap", "cheapest", "cheaper")) Command.FindCheapFuel else Command.FindFuel
        if (has("food", "something to eat", "somewhere to eat", "coffee", "cafe", "restaurant", "hungry") && (find || has("hungry", "stop") || t.trim().split(' ').size <= 2)) found += Command.FindFood
        if (has("services", "service station", "service area")) found += Command.NextServices
        // What was seen on the road. A question about it is not a report of it.
        val asks = has("where", "when", "find", "is there", "are there", "any", "avoid", "how")
        val limit = LIMIT.find(t)?.groupValues?.get(1)?.let { n -> n.toIntOrNull() ?: NUMBERS[n] }
        if (limit != null && limit in 10..70 && limit % 10 == 0) return Command.LimitIs(limit)
        if (has("speed limit", "the limit")) found += Command.WhatLimit
        if (has("why") && has("way", "route", "road", "going", "here")) return Command.Why
        if (!asks) SEEN.firstOrNull { (_, words) -> words.any { " $it " in t } }?.let { found += Command.Report(it.first) }
        if (has("parking", "car park", "park", "somewhere to park") && (find || t.trim().split(' ').size <= 2)) found += Command.FindParking
        if (has("charger", "chargers", "charging", "charge", "charging point") && (find || t.trim().split(' ').size <= 2)) found += Command.FindCharging
        if (has("road", "street", "route", "way") && has("blocked", "closed", "avoid", "shut", "block") && !has("lane", "lanes") && !has("why", "when", "is the")) found += Command.AvoidAhead(
            when {
                has("half a mile", "half mile") -> 805.0
                has("mile", "a mile", "one mile", "1 mile") -> 1609.0
                else -> 503.0
            },
        )
        if (has("pothole", "pot hole", "potholes")) found += Command.Pothole
        if (has("mark this", "mark here", "mark that", "map is wrong", "wrong here")) found += Command.Mark
        if (has("repeat", "say that again", "say it again", "what was that", "again", "pardon")) found += Command.Repeat
        if (has("unmute", "voice on", "sound on", "speak again", "turn on the voice", "turn the voice on")) found += Command.Unmute
        else if (has("mute", "be quiet", "quiet", "voice off", "sound off", "stop talking", "shut up", "turn off the voice", "turn the voice off")) found += Command.Mute
        if (Command.NextServices !in found && has("how long", "how far", "when will", "what time", "how much longer", "arrival time", "eta")) found += Command.HowLong
        if (has("end", "stop", "cancel", "finish", "exit") && has("navigation", "drive", "route", "trip", "guidance", "navigating", "directions") && !has("blocked", "closed", "avoid")) found += Command.EndDrive
        if (found.isEmpty()) {
            val words = t.trim().split(' ')
            if (words.size <= 3 && has("yes", "yeah", "yep", "ok", "okay", "do it", "please do")) return Command.Yes
            if (words.size <= 3 && has("no", "nope", "leave it", "cancel")) return Command.No
            STOP.find(t.trim())?.let { return Command.StopAt(it.groupValues[1]) }
            GO.find(t.trim())?.groupValues?.get(1)?.takeIf { it !in UNCLEAR }?.let { return Command.GoTo(it) }
        }
        return found.singleOrNull()
    }

    private val LIMIT = Regex(" limit (?:here |on this road )?(?:is|should be|says|has changed to) (?:now |really |actually )?([a-z0-9]+) ")
    private val NUMBERS = mapOf("ten" to 10, "twenty" to 20, "thirty" to 30, "forty" to 40, "fifty" to 50, "sixty" to 60, "seventy" to 70)
    /** The first that fits: "mobile camera" before "camera". */
    private val SEEN = listOf(
        "Crash" to listOf("crash", "accident", "collision", "crashed"),
        "Mobile speed camera" to listOf("mobile camera", "mobile speed camera", "camera van", "speed van", "speed trap"),
        "Police" to listOf("police", "police car"),
        "Flood" to listOf("flood", "flooded", "flooding", "deep water"),
        "Ice" to listOf("ice", "icy", "black ice"),
        "Blocked lane" to listOf("lane blocked", "lane is blocked", "blocked lane", "lane closed", "lane is closed", "lane closure", "broken down", "breakdown"),
        "Something on the road" to listOf("something on the road", "something in the road", "debris", "object on the road", "object in the road", "tree down", "fallen tree", "animal on the road", "animals on the road"),
        "Bad weather" to listOf("fog", "foggy", "heavy rain", "snow", "bad weather"),
        "Traffic" to listOf("traffic jam", "heavy traffic", "queue ahead", "traffic ahead", "standing traffic", "stuck in traffic"),
    )
    private val GO = Regex("^(?:please |ok |can you |could you )*(?:take me to|navigate to|drive to|drive me to|go to|directions to|get me to|head to) (?:the )?(.{3,60}?)(?: please)?$")
    private val STOP = Regex("^(?:please |ok |can you |could you )*(?:stop at|stop off at|add a stop at|go via|via) (?:the )?(.{3,60}?)(?: please)?$")
    private val UNCLEAR = setOf("home", "work", "there", "here", "sleep", "bed")
}
