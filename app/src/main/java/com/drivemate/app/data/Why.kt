package com.drivemate.app.data

import com.drivemate.app.engine.Planner

/** "Why this way?", in a sentence or two. Only what is known is said. */
object Why {
    /** The way picked in the preview. [seconds]: of each, told the same way. [kept]: what the driver keeps off, in words. */
    fun picked(o: Planner.Option, all: List<Planner.Option>, seconds: Map<Int, Double>, kept: List<String> = emptyList()): String {
        val off = if (kept.isEmpty()) "" else " It keeps off ${list(kept)}, as you asked."
        if (o.closed) return "Part of it is closed, but no other way was found.$off"
        when (o.goal) {
            RouteGoal.Shortest -> return "It is the shortest way.$off"
            RouteGoal.LeastFuel -> return "It should take the least fuel.$off"
            RouteGoal.Scenic -> return "It is the quieter, winding way you asked for.$off"
            RouteGoal.Quickest -> {}
        }
        val mine = seconds[o.index] ?: o.seconds
        val next = all.filter { it.index != o.index && !it.closed }.minByOrNull { seconds[it.index] ?: it.seconds } ?: return "It is the quickest way, and no other good one was found.$off"
        val by = Math.round((seconds[next.index] ?: next.seconds) / 60) - Math.round(mine / 60)
        val other = next.via.filterNot { it in o.via }.take(2)
        val name = if (other.isEmpty()) "the next best way" else "the way by ${list(other.map { "the $it" })}"
        return when {
            by >= 1 -> "It is the quickest, by ${minutes(by)} over $name."
            by == 0L -> "It takes as long as $name" + (if (next.metres - o.metres > 1600) ", and is shorter." else if (o.hard < next.hard) ", with easier junctions." else ".")
            else -> "You picked it. It takes ${minutes(-by)} longer than $name" + when {
                next.motorwayM - o.motorwayM > 3000 -> ", with less motorway."
                next.metres - o.metres > 1600 -> ", but is shorter."
                next.toll && !o.toll -> ", but has no toll."
                else -> "."
            }
        } + off
    }

    const val LEFT_ROUTE = "You left the route. This is the quickest way on from there."
    const val BLOCKED = "The road ahead was blocked. This goes round it."
    const val STOPS = "It goes by your stops."

    fun faster(savesS: Double?, closed: Boolean): String {
        val m = savesS?.let { Math.round(it / 60) } ?: 0
        return if (closed) "A road ahead is closed. This goes round it." else if (m >= 1) "Traffic changed. This way saved about ${minutes(m)}." else "Traffic changed. This way was quicker."
    }

    private fun minutes(m: Long) = "$m minute${if (m == 1L) "" else "s"}"
    private fun list(l: List<String>) = if (l.size < 2) l.joinToString() else l.dropLast(1).joinToString(", ") + " and " + l.last()
}
