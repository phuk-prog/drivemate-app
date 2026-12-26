package com.drivemate.app.dashcam

import java.io.File

/**
 * The dashcam's videos, in the app's own private folder: short pieces that are overwritten, the oldest first, and the ones the driver has
 * kept, which only the driver deletes. All of them together stay within the size the driver picked.
 */
class DashcamFiles(private val root: File) {
    private val loop = File(root, "loop")
    private val safe = File(root, "kept")

    /** One video: from when to when it was filmed, by the clock. */
    data class Piece(val file: File, val kept: Boolean) {
        val fromMs: Long get() = file.name.removePrefix(PREFIX).removeSuffix(ENDING).toLongOrNull() ?: file.lastModified()
        val toMs: Long get() = maxOf(fromMs, file.lastModified())
    }

    /** The newest first. */
    fun pieces(kept: Boolean): List<Piece> = (if (kept) safe else loop).listFiles { f -> f.name.startsWith(PREFIX) && f.name.endsWith(ENDING) }
        ?.map { Piece(it, kept) }?.sortedByDescending { it.fromMs }.orEmpty()

    fun bytes(kept: Boolean): Long = pieces(kept).sumOf { it.file.length() }

    /** What a crash left half written cannot be played: away with it. Only while nothing is being filmed. */
    fun tidy() { loop.listFiles { f -> f.name.endsWith(PART) }?.forEach { it.delete() } }

    /** A new file to film into; it counts as a video once it is [finish]ed. */
    fun fresh(): File {
        loop.mkdirs()
        return File.createTempFile("film", PART, loop)
    }

    /** [part] is whole now. Null: there was nothing in it. */
    fun finish(part: File, fromMs: Long, keep: Boolean): Piece? {
        if (part.length() == 0L) { part.delete(); return null }
        val to = File(if (keep) safe.also { it.mkdirs() } else loop, "$PREFIX$fromMs$ENDING")
        return if (part.renameTo(to)) Piece(to, keep) else null
    }

    fun keep(p: Piece): Boolean = p.kept || p.file.renameTo(File(safe.also { it.mkdirs() }, p.file.name))

    /** Keeps every piece with something in it from after [sinceMs]; how many there were. */
    fun keepSince(sinceMs: Long): Int = pieces(false).filter { it.toMs >= sinceMs }.count(::keep)

    /** Deletes the oldest pieces until there is room for the one being filmed and the next, within [limit] and with [FLOOR] left on the phone. */
    fun makeRoom(limit: Long, free: Long = root.usableSpace) {
        val all = pieces(false)
        var used = bytes(true) + all.sumOf { it.file.length() } + 2 * PIECE
        var left = free
        for (p in all.asReversed()) {
            if (used <= limit && left >= FLOOR) return
            val size = p.file.length()
            if (p.file.delete()) { used -= size; left += size }
        }
    }

    fun clearLoop() = pieces(false).forEach { it.file.delete() }

    /** What the phone could spare for the loop: free now, or taken by pieces that may be overwritten. */
    fun room(): Long = root.also { it.mkdirs() }.usableSpace + bytes(false)

    companion object {
        private const val PREFIX = "cam-"
        private const val ENDING = ".mp4"
        private const val PART = ".part"
        /** About half a minute of video. */
        const val PIECE = 30_000_000L
        /** Never fill the phone further than this: maps, and the phone itself, need it more. */
        const val FLOOR = 1_000_000_000L
        /** The loop has to hold the last two minutes and what is being filmed, or it is no use. */
        const val LEAST = 6 * PIECE
    }
}

/** Why nothing is filmed, in the words the driver sees once. */
enum class Why(val words: String) {
    NotAllowed("Dashcam off: camera permission is off"),
    Hot("Dashcam stopped: the phone is hot"),
    Battery("Dashcam stopped: the battery is low"),
    Storage("Dashcam stopped: the phone is nearly full"),
    Full("Dashcam stopped: kept videos fill its space"),
    Slow("Dashcam stopped so the map keeps up"),
    Taken("Dashcam stopped: another app has the camera"),
    Trouble("Dashcam stopped: the camera is not working"),
}

/** The phone as it is now. [battery] in per cent, -1 when not known; [heat] as in [com.drivemate.app.map.Heat]. */
data class Phone(val allowed: Boolean, val heat: Int, val battery: Int, val charging: Boolean, val room: Long, val kept: Long)

/** Guidance comes first: what the phone must stop filming for. Once stopped ([was]) it has to be clearly better before filming goes on. */
fun whyNot(p: Phone, limit: Long, was: Why? = null): Why? = when {
    !p.allowed -> Why.NotAllowed
    p.heat >= (if (was == Why.Hot) 1 else 2) -> Why.Hot
    !p.charging && p.battery in 0 until (if (was == Why.Battery) 25 else 20) -> Why.Battery
    p.battery in 0 until 10 -> Why.Battery // charging, and still nearly empty: the phone needs all of it
    p.room < DashcamFiles.FLOOR + DashcamFiles.LEAST * (if (was == Why.Storage) 2 else 1) -> Why.Storage
    p.kept + DashcamFiles.LEAST > limit -> Why.Full
    else -> null
}
