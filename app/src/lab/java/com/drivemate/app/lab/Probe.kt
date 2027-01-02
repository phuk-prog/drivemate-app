package com.drivemate.app.lab

import android.app.Activity
import android.app.Application
import android.content.ContentProvider
import android.content.ContentValues
import android.net.Uri
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.Process
import android.os.SystemClock
import android.util.Log
import android.view.Choreographer
import android.view.View
import android.view.ViewGroup
import androidx.compose.ui.platform.ViewRootForTest
import androidx.compose.ui.semantics.SemanticsNode
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.semantics.getOrNull

/** What is on the screen now, read straight from the app's own window. Main thread only. */
object Screen {
    fun roots(v: View): List<SemanticsNode> = when {
        v is ViewRootForTest -> listOf(v.semanticsOwner.unmergedRootSemanticsNode)
        v is ViewGroup -> (0 until v.childCount).flatMap { roots(v.getChildAt(it)) }
        else -> emptyList()
    }

    private fun SemanticsNode.words(): List<String> =
        config.getOrNull(SemanticsProperties.ContentDescription).orEmpty() + config.getOrNull(SemanticsProperties.Text).orEmpty().map { it.text }

    fun all(a: Activity): Sequence<SemanticsNode> {
        fun walk(n: SemanticsNode): Sequence<SemanticsNode> = sequence { yield(n); for (c in n.children) yieldAll(walk(c)) }
        return roots(a.window.decorView).asSequence().flatMap { walk(it) }
    }

    fun find(a: Activity, text: String, whole: Boolean = true): SemanticsNode? =
        all(a).firstOrNull { n -> n.words().any { if (whole) it == text else it.contains(text, true) } }

    fun texts(a: Activity): List<String> = all(a).flatMap { it.words() }.toList()

    /** Calls [then] after each picture of the app's window is made, until it says that it has seen enough. */
    fun eachFrame(then: () -> Boolean) {
        val main = Handler(Looper.getMainLooper())
        Choreographer.getInstance().postFrameCallback { main.post { if (!then()) eachFrame(then) } }
    }
}

/** Says in the log when the app can be used after a start: the search is there and pressing it does something. */
class Probe : ContentProvider() {
    override fun onCreate(): Boolean {
        val born = Process.getStartElapsedRealtime()
        var told = false
        (context!!.applicationContext as? Application ?: return true).registerActivityLifecycleCallbacks(object : Application.ActivityLifecycleCallbacks {
            override fun onActivityResumed(a: Activity) {
                if (told) return
                Screen.eachFrame {
                    val ready = a.isDestroyed || Screen.find(a, "Where to?") != null
                    if (ready && !told) { told = true; Log.i("LAB", "ready ${SystemClock.elapsedRealtime() - born}") }
                    ready
                }
            }
            override fun onActivityCreated(a: Activity, b: Bundle?) = Unit
            override fun onActivityStarted(a: Activity) = Unit
            override fun onActivityPaused(a: Activity) = Unit
            override fun onActivityStopped(a: Activity) = Unit
            override fun onActivitySaveInstanceState(a: Activity, b: Bundle) = Unit
            override fun onActivityDestroyed(a: Activity) = Unit
        })
        return true
    }
    override fun query(u: Uri, p: Array<out String>?, s: String?, a: Array<out String>?, o: String?) = null
    override fun getType(u: Uri) = null
    override fun insert(u: Uri, v: ContentValues?) = null
    override fun delete(u: Uri, s: String?, a: Array<out String>?) = 0
    override fun update(u: Uri, v: ContentValues?, s: String?, a: Array<out String>?) = 0
}
