package com.drivemate.app.data

import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.content.Context
import java.io.InputStream
import java.util.Date

/**
 * Why the app stopped the last times, in Android's own words, for what [CrashLog] cannot catch: a crash in the C++ engine, a screen that
 * froze, too little memory. Read at the next start and added to the same file. Nothing is sent anywhere.
 */
object ExitLog {
    private const val MOST_LINES = 60

    /** Off the main thread. */
    fun read(context: Context) {
        val kept = context.getSharedPreferences("exits", Context.MODE_PRIVATE)
        val seen = kept.getLong("seen", 0)
        val all = runCatching { context.getSystemService(ActivityManager::class.java).getHistoricalProcessExitReasons(context.packageName, 0, 10) }.getOrDefault(emptyList())
        val new = all.filter { it.timestamp > seen }
        if (new.isEmpty()) return
        // The oldest first, as in the file. A crash in Kotlin is there already, with more to it.
        for (x in new.sortedBy { it.timestamp }) {
            val what = words(x.reason) ?: continue
            val more = runCatching { x.traceInputStream?.use { lines(it, x.reason == ApplicationExitInfo.REASON_CRASH_NATIVE) } }.getOrNull().orEmpty()
            CrashLog.add(context, "${Date(x.timestamp)} · $what\n${x.description.orEmpty()} · memory ${x.pss / 1024} MB\n" + more.joinToString("\n"))
        }
        kept.edit().putLong("seen", new.maxOf { it.timestamp }).apply()
    }

    private fun words(reason: Int): String? = when (reason) {
        ApplicationExitInfo.REASON_CRASH_NATIVE -> "The engine crashed"
        ApplicationExitInfo.REASON_ANR -> "The app did not answer"
        ApplicationExitInfo.REASON_LOW_MEMORY -> "Android needed the memory"
        ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE -> "Android stopped the app: it used too much"
        ApplicationExitInfo.REASON_INITIALIZATION_FAILURE -> "The app did not start"
        else -> null
    }

    /** A frozen app's trace is text. An engine crash's is a binary record: what can be read in it, which holds the names of the functions. */
    private fun lines(from: InputStream, binary: Boolean): List<String> {
        val bytes = from.readNBytes(2_000_000)
        if (!binary) return String(bytes, Charsets.UTF_8).lines().take(MOST_LINES)
        val out = mutableListOf<String>()
        val word = StringBuilder()
        for (b in bytes) {
            val c = b.toInt()
            if (c in 32..126) { word.append(c.toChar()); continue }
            if (word.length >= 6) out += word.toString()
            word.clear()
            if (out.size > 5_000) break
        }
        // Signals, reasons and our own functions; not the lists of files and registers.
        return out.filter { "dm::" in it || "SIG" in it || "Java_com_drivemate" in it || "abort" in it || "libdrivemate" in it || "N2dm" in it }.distinct().take(MOST_LINES)
    }
}
