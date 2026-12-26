package com.drivemate.app

import android.graphics.Bitmap
import android.graphics.Canvas
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.os.Debug
import androidx.test.platform.app.InstrumentationRegistry
import com.drivemate.app.map.LabelOverlay
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.MapRenderer
import com.drivemate.app.map.RouteMarkers
import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/**
 * A picture of the map makes nothing anew once a drive is under way, so there is nothing for Android to tidy up in the middle of a
 * junction. Android counts what this one thread makes, whatever else the emulator is doing. How long the tidying takes on a phone is
 * not tested here: the app counts that itself (Settings, and the drive log).
 */
class FrameCostTest {
    private val tools = InstrumentationRegistry.getInstrumentation()

    @Suppress("DEPRECATION") // still counted, and there is no other way for one thread
    private fun made(what: () -> Unit): Int {
        Debug.startAllocCounting()
        try {
            Debug.resetThreadAllocCount()
            what()
            return Debug.getThreadAllocCount()
        } finally {
            Debug.stopAllocCounting()
        }
    }

    @Test fun a_picture_makes_nothing_anew() {
        val keep = arrayOfNulls<Any>(1000)
        assertTrue("the counting works", made { for (i in keep.indices) keep[i] = FloatArray(4) } >= 1000)

        val map = File(tools.targetContext.cacheDir, "frame-cost.pmtiles")
        tools.context.assets.open("north-west-england.pmtiles").use { i -> map.outputStream().use { i.copyTo(it) } }
        val engine = MapEngine(tools.targetContext)
        val dpy = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        EGL14.eglInitialize(dpy, IntArray(2), 0, IntArray(2), 1)
        val configs = arrayOfNulls<EGLConfig>(1)
        val attrs = intArrayOf(
            EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_STENCIL_SIZE, 8,
            EGL14.EGL_RENDERABLE_TYPE, 0x40, EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT, EGL14.EGL_NONE,
        )
        assertTrue(EGL14.eglChooseConfig(dpy, attrs, 0, configs, 0, 1, IntArray(1), 0))
        val ctx = EGL14.eglCreateContext(dpy, configs[0], EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE), 0)
        val surface = EGL14.eglCreatePbufferSurface(dpy, configs[0], intArrayOf(EGL14.EGL_WIDTH, W, EGL14.EGL_HEIGHT, H, EGL14.EGL_NONE), 0)
        assertTrue(EGL14.eglMakeCurrent(dpy, surface, surface, ctx))
        try {
            assertEquals(emptyList<String>(), engine.loadFiles(listOf(map)))
            // Straight across Oldham, with everything on the way that is drawn on a road.
            engine.setRoute(doubleArrayOf(FROM_LAT, FROM_LON, TO_LAT, TO_LON))
            val kinds = doubleArrayOf(RouteMarkers.CAMERA.toDouble(), RouteMarkers.SIGNAL.toDouble(), RouteMarkers.HUMP.toDouble())
            engine.setMarkers((1..12).flatMap { listOf(kinds[it % 3], it * 50.0) }.toDoubleArray() + doubleArrayOf(RouteMarkers.DESTINATION.toDouble(), 1e8))
            engine.setNextRoad("A long name for a road to come")
            val overlay = LabelOverlay(tools.targetContext)
            val renderer = MapRenderer(engine, 2f, overlay)
            renderer.keepClear = floatArrayOf(0f, 0f, W.toFloat(), 200f)
            renderer.onSurfaceCreated(null, null)
            renderer.onSurfaceChanged(null, W, H)
            val canvas = Canvas(Bitmap.createBitmap(W, H, Bitmap.Config.ARGB_8888))
            var labels = 0
            /** The first 200 m of it. The car is told of its place every tenth picture. */
            fun drive(pictures: Int, waitMs: Long) {
                labels = 0
                for (k in 0 until pictures) {
                    if (k % 10 == 0) {
                        val m = 200.0 * k / pictures
                        val f = m / LENGTH_M
                        engine.updateCar(android.os.SystemClock.elapsedRealtimeNanos() / 1e9, FROM_LAT + (TO_LAT - FROM_LAT) * f, FROM_LON + (TO_LON - FROM_LON) * f,
                            10.0, 228.0, true, m, 400.0)
                    }
                    renderer.onDrawFrame(null)
                    overlay.onDraw(canvas)
                    labels = maxOf(labels, overlay.swap.latest().count)
                    if (waitMs > 0) Thread.sleep(waitMs)
                }
            }
            // The whole way first: the map loads, and each name is made into a text once.
            drive(200, 25)
            drive(200, 0)
            val n = made { drive(PICTURES, 0) }
            File(tools.targetContext.filesDir, "score.tsv").appendText("FRAMES\t$n things made in $PICTURES pictures, up to $labels labels in one\n")
            assertTrue("something to draw: $labels", labels >= 3)
            // A name seen for the first time is made then: a few, not some for every picture.
            assertTrue("$n things made in $PICTURES pictures", n <= PICTURES / 10)
        } finally {
            engine.close()
            EGL14.eglMakeCurrent(dpy, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
            EGL14.eglDestroySurface(dpy, surface)
            EGL14.eglDestroyContext(dpy, ctx)
            map.delete()
        }
    }

    private companion object {
        const val W = 720
        const val H = 1280
        const val PICTURES = 300
        const val FROM_LAT = 53.526
        const val FROM_LON = -2.088
        const val TO_LAT = 53.517
        const val TO_LON = -2.105
        const val LENGTH_M = 1505.0
    }
}
