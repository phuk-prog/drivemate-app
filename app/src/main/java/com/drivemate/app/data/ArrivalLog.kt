package com.drivemate.app.data

import android.content.Context
import org.json.JSONObject
import java.io.File
import kotlin.math.abs
import kotlin.math.roundToInt

/**
 * How right the arrival times were: for each finished drive, the time said at the start and the time it took. No places, and on this
 * phone only. This is the only true test of arrival times there is: real drives, which no computer test can stand in for.
 */
class ArrivalLog(private val file: File) {
    constructor(context: Context) : this(File(context.filesDir, "arrivals.jsonl"))

    /** [live]: live traffic was known at the start. [oneRoute]: no stop added and no new route on the way. */
    data class Drive(val atMs: Long, val saidS: Double, val tookS: Double, val metres: Double, val live: Boolean, val oneRoute: Boolean) {
        val off: Double get() = (saidS - tookS) / tookS
        val kind: Kind get() = (metres / METRES_PER_MILE / (saidS / 3600)).let { if (it < 24) Kind.Town else if (it < 45) Kind.Mixed else Kind.Fast }
    }

    enum class Kind(val words: String) { Town("In town"), Mixed("Town and country"), Fast("Mostly fast roads") }

    /** [outPct]: the average miss, early or late; [leanPct]: above 0 the time said was too long. */
    data class Score(val drives: Int, val outPct: Double, val leanPct: Double)

    @Synchronized
    fun add(d: Drive) {
        // A drive of a minute, or one that was left running overnight, says nothing.
        if (d.saidS < 180 || d.tookS < 60 || d.tookS > 4 * d.saidS || !d.saidS.isFinite()) return
        val lines = (read() + d).takeLast(KEEP).joinToString("") { x ->
            JSONObject().put("at", x.atMs).put("said", x.saidS.roundToInt()).put("took", x.tookS.roundToInt()).put("m", x.metres.roundToInt()).put("live", x.live).put("one", x.oneRoute).toString() + "\n"
        }
        runCatching {
            val next = File(file.path + ".new")
            next.writeText(lines)
            next.renameTo(file)
        }
    }

    @Synchronized
    fun read(): List<Drive> = if (!file.exists()) emptyList() else file.readLines().mapNotNull { l ->
        runCatching { JSONObject(l).let { Drive(it.getLong("at"), it.getDouble("said"), it.getDouble("took"), it.getDouble("m"), it.getBoolean("live"), it.getBoolean("one")) } }.getOrNull()
    }

    fun clear() { file.delete() }

    companion object {
        private const val KEEP = 400

        fun score(l: List<Drive>): Score? = if (l.isEmpty()) null else Score(l.size, 100 * l.map { abs(it.off) }.average(), 100 * l.map { it.off }.average())

        /** What to say about them: in all, then by kind of drive and with or without live traffic where there are enough to say. */
        fun lines(all: List<Drive>): List<String> {
            val l = all.filter { it.oneRoute }
            val s = score(l) ?: return emptyList()
            fun say(name: String, x: Score) = "$name: ${x.outPct.roundToInt()}% out over ${x.drives} drive${if (x.drives == 1) "" else "s"}" +
                when { x.leanPct >= 3 -> ", mostly said too long"; x.leanPct <= -3 -> ", mostly said too short"; else -> "" }
            return buildList {
                add(say("Arrival times", s))
                val groups = Kind.entries.map { k -> k.words to l.filter { it.kind == k } } + listOf("With live traffic" to l.filter { it.live }, "Without it" to l.filter { !it.live })
                for ((name, g) in groups) if (g.size >= 5 && g.size < l.size) add(say(name, score(g)!!))
            }
        }
    }
}
