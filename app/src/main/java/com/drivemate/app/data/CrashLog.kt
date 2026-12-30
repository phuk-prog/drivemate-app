package com.drivemate.app.data

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import java.io.File
import java.io.PrintWriter
import java.io.StringWriter
import java.util.Date

/**
 * Keeps the last crashes on the phone, in a file the driver can share. Nothing is sent anywhere
 * (no cloud). Keeps the newest part of the file once it passes [MAX_BYTES].
 */
object CrashLog {
    private const val MAX_BYTES = 60_000L

    fun file(context: Context): File = File(File(context.filesDir, "crash"), "last-crash.txt")

    /** Writes any uncaught crash to the log, then lets the app die as usual. */
    fun install(context: Context) {
        val app = context.applicationContext
        val previous = Thread.getDefaultUncaughtExceptionHandler()
        Thread.setDefaultUncaughtExceptionHandler { thread, error ->
            runCatching { write(app, thread.name, error) }
            previous?.uncaughtException(thread, error)
        }
    }

    private fun write(context: Context, thread: String, error: Throwable) {
        val trace = StringWriter().also { error.printStackTrace(PrintWriter(it)) }.toString()
        val entry = "${Date()} · DriveMate ${versionName(context)} · Android ${Build.VERSION.RELEASE} · " +
            "${Build.MODEL}\nThread $thread\n$trace"
        add(context, entry)
    }

    /** Puts [entry] at the end of the file. */
    @Synchronized
    internal fun add(context: Context, entry: String) {
        val f = file(context)
        f.parentFile?.mkdirs()
        val old = if (f.exists()) f.readText() else ""
        val kept = if (old.length > MAX_BYTES) old.takeLast((MAX_BYTES / 2).toInt()) else old
        f.writeText(kept + entry + "\n\n")
    }

    private fun versionName(context: Context): String = runCatching {
        context.packageManager.getPackageInfo(context.packageName, PackageManager.PackageInfoFlags.of(0)).versionName
    }.getOrNull() ?: "?"
}
