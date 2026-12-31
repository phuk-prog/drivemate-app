package com.drivemate.app.ui

import android.app.Application
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

/**
 * Stands in for DriveMateApp in screen tests: the real app starts the map engine, which needs GL. Robolectric makes one
 * for each test and ends it with the test, so it also keeps the time: a test that hangs is named, shown where it stands, and stopped.
 */
class ScreenTestApp : Application() {
    private val over = CountDownLatch(1)

    override fun onCreate() {
        super.onCreate()
        val test = Thread.currentThread()
        val seconds = maxOf(120L, 20L * (System.getenv("DM_DRIVES")?.toLongOrNull() ?: 0))
        thread(isDaemon = true, name = "test time limit") {
            if (over.await(seconds, TimeUnit.SECONDS)) return@thread
            println("HANG\tover $seconds s, standing at:\n" + test.stackTrace.joinToString("\n") { "    $it" })
            test.interrupt()
            if (over.await(30, TimeUnit.SECONDS)) return@thread
            println("HANG\tdoes not stop: the tests end here")
            Runtime.getRuntime().halt(1)
        }
    }

    override fun onTerminate() {
        over.countDown()
        super.onTerminate()
    }
}
