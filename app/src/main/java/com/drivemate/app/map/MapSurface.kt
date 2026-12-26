package com.drivemate.app.map

import android.annotation.SuppressLint
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.ui.input.pointer.pointerInput
import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.opengl.GLSurfaceView
import android.os.SystemClock
import android.view.View
import android.widget.FrameLayout
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.compose.LocalLifecycleOwner
import javax.microedition.khronos.egl.EGL10
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.egl.EGLDisplay
import javax.microedition.khronos.opengles.GL10
import kotlin.math.max

/**
 * The map on screen: a GL view the engine draws into, with the labels drawn on
 * top by Android's text engine. [centerY]: where the car sits, as a fraction of
 * the height (low, so more road ahead shows).
 */
@Composable
fun DriveMap(
    engine: MapEngine, look: MapEngine.Look, centerY: Float, modifier: Modifier = Modifier,
    /** Screen boxes (x0, y0, x1, y1 in pixels, ...) covered by cards: no labels there. */
    keepClear: FloatArray = FloatArray(0),
) {
    val context = LocalContext.current
    val holder = remember { MapViews(context, engine) }
    holder.renderer.keepClear = keepClear
    val night = look == MapEngine.Look.Night || look == MapEngine.Look.Black
    holder.renderer.look = look
    holder.renderer.centerY = centerY
    holder.labels.night = night
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lifecycle) {
        val obs = LifecycleEventObserver { _, e ->
            when (e) {
                Lifecycle.Event.ON_RESUME -> holder.resume()
                Lifecycle.Event.ON_PAUSE -> holder.pause()
                else -> {}
            }
        }
        lifecycle.addObserver(obs)
        if (lifecycle.currentState.isAtLeast(Lifecycle.State.RESUMED)) holder.resume()
        onDispose {
            lifecycle.removeObserver(obs)
            holder.pause()
        }
    }
    val position = remember { androidx.compose.runtime.mutableLongStateOf(0L) }
    androidx.compose.runtime.LaunchedEffect(position.longValue) {
        if (position.longValue > 0L) {
            kotlinx.coroutines.delay(8000)
            engine.recentre()
        }
    }
    DisposableEffect(engine) { onDispose { engine.recentre() } }
    AndroidView(factory = { holder.frame }, modifier = modifier.pointerInput(engine) {
        detectTransformGestures { centre, pan, scale, _ ->
            engine.gesture(centre.x, centre.y, pan.x, pan.y, scale)
            position.longValue++
        }
    })
}

private class MapViews(context: Context, private val engine: MapEngine) {
    val labels = LabelOverlay(context)
    val renderer = MapRenderer(engine, context.resources.displayMetrics.density, labels)
    @SuppressLint("ViewConstructor")
    val gl = GLSurfaceView(context).apply {
        setEGLContextClientVersion(3)
        setEGLConfigChooser(MsaaConfigChooser())
        preserveEGLContextOnPause = true
        setRenderer(renderer)
        renderMode = GLSurfaceView.RENDERMODE_WHEN_DIRTY
    }
    val frame = FrameLayout(context).apply {
        addView(gl)
        addView(labels)
    }

    // The screen's own beat, and a picture on as many of its beats as are worth it now.
    private var drawnNs = 0L
    private var going = false
    private val beat = object : android.view.Choreographer.FrameCallback {
        override fun doFrame(nowNs: Long) {
            if (!going) return
            val gap = 1_000_000_000L / Heat.fps(engine.pace, engine.touched)
            if (nowNs - drawnNs >= gap - 4_000_000L) {
                drawnNs = nowNs
                gl.requestRender()
            }
            android.view.Choreographer.getInstance().postFrameCallback(this)
        }
    }

    fun resume() {
        gl.onResume()
        if (going) return
        going = true
        android.view.Choreographer.getInstance().postFrameCallback(beat)
    }

    fun pause() {
        going = false
        gl.onPause()
    }
}

private class MapRenderer(
    private val engine: MapEngine,
    private val density: Float,
    private val overlay: LabelOverlay,
) : GLSurfaceView.Renderer {
    @Volatile var look = MapEngine.Look.Night
    @Volatile var centerY = 0.68f
    @Volatile var keepClear = FloatArray(0)
    private var width = 1
    private var height = 1
    private var lastLook: MapEngine.Look? = null
    private var keep = FloatArray(4)

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        // A new GL context: whatever the engine had on the GPU is gone, and this view draws from now on.
        engine.claim(this)
    }

    override fun onSurfaceChanged(gl: GL10?, w: Int, h: Int) {
        width = w
        height = h
    }

    override fun onDrawFrame(gl: GL10?) {
        FrameStats.frame(System.nanoTime())
        engine.setBuildings(Heat.level == 0)
        if (lastLook != look) {
            engine.setLook(look)
            lastLook = look
        }
        // Keep labels off the car.
        val cx = width / 2f
        val cy = height * centerY
        val r = 56 * density
        // (The same array again while the cards stay as many: nothing new to clear away sixty times a second.)
        val cards = keepClear
        if (keep.size != 4 + cards.size) keep = FloatArray(4 + cards.size)
        keep[0] = cx - r; keep[1] = cy - r; keep[2] = cx + r; keep[3] = cy + r
        cards.copyInto(keep, 4)
        val l = engine.render(this, SystemClock.elapsedRealtimeNanos() / 1e9, width, height, density, centerY, keep) ?: return
        overlay.post { overlay.show(l) }
    }
}

/** 4x multisampling (smooth road edges) with a stencil buffer; without multisampling if the phone has none. */
/**
 * Frames per second and the slowest frame, over the last five seconds, for the Settings screen
 * (bundle 4, item 18: measure the map's frame rate on the phone).
 */
object FrameStats {
    @Volatile var fps: Double = 0.0
    @Volatile var worstMs: Double = 0.0
    private var windowStart = 0L
    private var frames = 0
    private var worst = 0.0
    private var last = 0L

    @Synchronized
    fun frame(nowNs: Long) {
        // The map was not on the screen for a while: that is not a slow picture. Counting starts again.
        if (last != 0L && nowNs - last > 2_000_000_000L) { last = nowNs; windowStart = nowNs; frames = 0; worst = 0.0; return }
        if (last != 0L) worst = maxOf(worst, (nowNs - last) / 1e6)
        last = nowNs
        if (windowStart == 0L) windowStart = nowNs
        frames++
        val span = (nowNs - windowStart) / 1e9
        if (span >= 5.0) {
            fps = frames / span
            worstMs = worst
            frames = 0
            worst = 0.0
            windowStart = nowNs
        }
    }
}

private class MsaaConfigChooser : GLSurfaceView.EGLConfigChooser {
    override fun chooseConfig(egl: EGL10, display: EGLDisplay): EGLConfig {
        // Depth is for buildings with their height: a phone without it does without them.
        for (depth in intArrayOf(16, 0)) for (samples in intArrayOf(4, 0)) {
            val attrs = intArrayOf(
                EGL10.EGL_RED_SIZE, 8, EGL10.EGL_GREEN_SIZE, 8, EGL10.EGL_BLUE_SIZE, 8,
                EGL10.EGL_STENCIL_SIZE, 8, EGL10.EGL_DEPTH_SIZE, depth, EGL10.EGL_RENDERABLE_TYPE, 0x40, // EGL_OPENGL_ES3_BIT_KHR
                EGL10.EGL_SAMPLE_BUFFERS, if (samples > 0) 1 else 0, EGL10.EGL_SAMPLES, samples,
                EGL10.EGL_NONE,
            )
            val found = IntArray(1)
            val configs = arrayOfNulls<EGLConfig>(1)
            if (egl.eglChooseConfig(display, attrs, configs, 1, found) && found[0] > 0) return configs[0]!!
        }
        throw IllegalStateException("No OpenGL ES 3 configuration with a stencil buffer")
    }
}

/** Draws the engine's labels: road names along the road, road numbers as UK sign chips, place names. */
private class LabelOverlay(context: Context) : View(context) {
    var night = true
    private var labels = MapEngine.Labels(FloatArray(0), emptyList())
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply { typeface = Typeface.DEFAULT }
    private val bold = Paint(Paint.ANTI_ALIAS_FLAG).apply { typeface = Typeface.DEFAULT_BOLD }
    private val halo = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeJoin = Paint.Join.ROUND }
    private val chip = Paint(Paint.ANTI_ALIAS_FLAG)
    private val rect = RectF()

    fun show(l: MapEngine.Labels) {
        labels = l
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val d = labels.data
        val haloColor = if (night) 0xFF08111F.toInt() else Color.WHITE
        for (i in labels.texts.indices) {
            val kind = d[i * 6].toInt()
            val x = d[i * 6 + 1]
            val y = d[i * 6 + 2]
            val angle = Math.toDegrees(d[i * 6 + 3].toDouble()).toFloat()
            val size = d[i * 6 + 4]
            val alpha = (d[i * 6 + 5] * 255).toInt().coerceIn(0, 255)
            val s = labels.texts[i]
            if (kind >= RouteMarkers.CAMERA) {
                RouteMarkers.draw(canvas, chip, kind, s, x, y, size, alpha, night)
                chip.reset()
                chip.isAntiAlias = true
                continue
            }
            canvas.save()
            canvas.translate(x, y)
            if (angle != 0f) canvas.rotate(angle)
            when (kind) {
                2 -> { // road number, as on UK signs: motorways (and A-road motorways) blue, others green
                    val motorway = s.startsWith("M") || s.endsWith("(M)")
                    bold.textSize = size
                    val w = bold.measureText(s)
                    val pad = size * 0.35f
                    rect.set(-w / 2 - pad, -size * 0.72f, w / 2 + pad, size * 0.5f)
                    chip.color = if (motorway) 0xFF0B3C9A.toInt() else 0xFF006B3F.toInt()
                    chip.alpha = alpha
                    canvas.drawRoundRect(rect, size * 0.25f, size * 0.25f, chip)
                    chip.color = Color.WHITE
                    chip.alpha = alpha
                    chip.style = Paint.Style.STROKE
                    chip.strokeWidth = max(1f, size * 0.08f)
                    canvas.drawRoundRect(rect, size * 0.25f, size * 0.25f, chip)
                    chip.style = Paint.Style.FILL
                    bold.color = if (motorway) Color.WHITE else 0xFFFFD200.toInt()
                    bold.alpha = alpha
                    canvas.drawText(s, -w / 2, size * 0.35f, bold)
                }
                else -> {
                    val p = if (kind == 0) bold else text
                    p.textSize = size
                    halo.textSize = size
                    halo.typeface = p.typeface
                    halo.strokeWidth = size * 0.22f
                    halo.color = haloColor
                    halo.alpha = (alpha * 0.9f).toInt()
                    p.color = when {
                        kind == 0 && night -> 0xFFEAF1FF.toInt()
                        kind == 0 -> 0xFF1E2837.toInt()
                        night -> 0xFFBECDE4.toInt()
                        else -> 0xFF3C4655.toInt()
                    }
                    p.alpha = alpha
                    val w = p.measureText(s)
                    canvas.drawText(s, -w / 2, size * 0.35f, halo)
                    canvas.drawText(s, -w / 2, size * 0.35f, p)
                }
            }
            canvas.restore()
        }
    }
}
