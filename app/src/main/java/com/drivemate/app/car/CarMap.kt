package com.drivemate.app.car

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.Typeface
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.opengl.GLES30
import android.opengl.GLUtils
import android.os.SystemClock
import android.view.Surface
import androidx.car.app.CarContext
import androidx.car.app.SurfaceCallback
import androidx.car.app.SurfaceContainer
import com.drivemate.app.DriveMateApp
import com.drivemate.app.map.MapEngine
import com.drivemate.app.map.RouteMarkers
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.concurrent.thread

/**
 * The map on the car's screen: DriveMate's renderer drawing into the surface
 * Android Auto gives us, on its own GL thread, with road names and the speed
 * drawn on top. It has its own map (sharing the route and car through the app's feed).
 */
class CarMap(private val car: CarContext, /** Behind the steering wheel: the map and nothing on it, as Google's rules for cars ask. */ private val bare: Boolean = false) : SurfaceCallback {
    private val app = car.applicationContext as DriveMateApp
    private val engine = MapEngine(car.applicationContext)
    @Volatile private var surface: Surface? = null
    @Volatile private var width = 0
    @Volatile private var height = 0
    @Volatile private var dpi = 160
    @Volatile private var visible = Rect()
    @Volatile private var stable = Rect()
    @Volatile private var running = false
    private var worker: Thread? = null
    /** Speed and limit for the corner of the car map (set from the screen). */
    @Volatile var speedMph = -1
    @Volatile var limitMph = 0
    /** As on the phone, which allows 1 mph over. */
    @Volatile var overLimit = false

    init {
        app.feed.add(engine)
    }

    override fun onSurfaceAvailable(c: SurfaceContainer) {
        stop()
        surface = c.surface
        width = c.width
        height = c.height
        dpi = c.dpi
        if (surface != null && width > 0 && height > 0) start()
    }

    private val timer = android.os.Handler(android.os.Looper.getMainLooper())
    private val recentre = Runnable { if (running) engine.recentre() }

    override fun onScroll(distanceX: Float, distanceY: Float) {
        if (!running) return
        engine.gesture(width / 2f, height / 2f, -distanceX, -distanceY, 1f)
        timer.removeCallbacks(recentre)
        timer.postDelayed(recentre, 8000L)
    }

    override fun onScale(focusX: Float, focusY: Float, scaleFactor: Float) {
        if (!running) return
        engine.gesture(if (focusX < 0) width / 2f else focusX, if (focusY < 0) height / 2f else focusY,
            0f, 0f, scaleFactor)
        timer.removeCallbacks(recentre)
        timer.postDelayed(recentre, 8000L)
    }

    override fun onSurfaceDestroyed(c: SurfaceContainer) = stop()

    override fun onVisibleAreaChanged(r: Rect) {
        visible = Rect(r)
    }

    /** What no button or bar of the car's will ever cover, for what must stay put. */
    override fun onStableAreaChanged(r: Rect) {
        stable = Rect(r)
    }

    /** Where the speed goes: inside both, so that it neither jumps nor is covered; the visible part alone when they do not agree. */
    internal fun safe(into: Rect = Rect()): Rect {
        into.set(visible)
        if (stable.isEmpty || !into.intersect(stable) || into.width() <= 150 || into.height() <= 100) into.set(visible)
        return into
    }

    // The free part of the screen as it is drawn: it glides to where it now is, so that the map does not jump.
    private var midX = Float.NaN
    private var midY = Float.NaN

    private fun glide(now: Float, to: Float) = if (now.isNaN() || Math.abs(to - now) < 0.0005f) to else now + (to - now) * 0.12f

    fun close() {
        stop()
        app.feed.remove(engine)
        engine.close()
    }

    private fun start() {
        running = true
        val s = surface ?: return
        worker = thread(name = "DriveMate car map") { loop(s) }
    }

    private fun stop() {
        timer.removeCallbacks(recentre)
        if (running) engine.recentre()
        running = false
        worker?.join(2000)
        worker = null
    }

    private fun FloatArray.box(at: Int, x0: Float, y0: Float, x1: Float, y1: Float) {
        this[at] = x0; this[at + 1] = y0; this[at + 2] = x1; this[at + 3] = y1
    }

    private fun loop(s: Surface) {
        val dpy: EGLDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        EGL14.eglInitialize(dpy, IntArray(2), 0, IntArray(2), 1)
        val configs = arrayOfNulls<EGLConfig>(1)
        val n = IntArray(1)
        val attrs = intArrayOf(
            EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_STENCIL_SIZE, 8,
            EGL14.EGL_RENDERABLE_TYPE, 0x40, EGL14.EGL_SAMPLE_BUFFERS, 1, EGL14.EGL_SAMPLES, 4, EGL14.EGL_NONE,
        )
        if (!EGL14.eglChooseConfig(dpy, attrs, 0, configs, 0, 1, n, 0) || n[0] == 0) {
            attrs[attrs.size - 4] = 0
            attrs[attrs.size - 2] = 0
            EGL14.eglChooseConfig(dpy, attrs, 0, configs, 0, 1, n, 0)
        }
        val ctx: EGLContext = EGL14.eglCreateContext(dpy, configs[0], EGL14.EGL_NO_CONTEXT, intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE), 0)
        val win: EGLSurface = EGL14.eglCreateWindowSurface(dpy, configs[0], s, intArrayOf(EGL14.EGL_NONE), 0)
        EGL14.eglMakeCurrent(dpy, win, win, ctx)
        engine.claim(this)
        val overlay = Overlay()
        val density = dpi / 160f
        // Used again for every picture.
        val labels = MapEngine.Labels()
        val car4 = FloatArray(4)
        val car20 = FloatArray(20)
        while (running) {
            val t0 = SystemClock.elapsedRealtime()
            engine.setLook(if (car.isDarkMode) MapEngine.Look.Night else MapEngine.Look.Day)
            val v = visible
            // The car sits low in the part of the screen the car's own controls leave free.
            midY = glide(midY, if (v.height() > 0) (v.top + v.height() * 0.72f) / height else 0.7f)
            midX = glide(midX, if (v.width() > 0) v.exactCenterX() / width else 0.5f)
            val centerY = midY
            val r = 48 * density
            val cx = midX * width
            // No names under the car, nor under the car's own cards and bars.
            val keep = if (v.isEmpty) car4 else car20
            keep.box(0, cx - r, centerY * height - r, cx + r, centerY * height + r)
            if (!v.isEmpty) {
                val w = width.toFloat()
                val h = height.toFloat()
                keep.box(4, 0f, 0f, v.left.toFloat(), h)
                keep.box(8, v.right.toFloat(), 0f, w, h)
                keep.box(12, 0f, 0f, w, v.top.toFloat())
                keep.box(16, 0f, v.bottom.toFloat(), w, h)
            }
            engine.setBuildings(com.drivemate.app.map.Heat.level == 0)
            if (engine.render(this, SystemClock.elapsedRealtimeNanos() / 1e9, width, height, density, centerY, keep, midX, labels))
                overlay.draw(labels, density)
            EGL14.eglSwapBuffers(dpy, win)
            // About 30 frames a second is smooth in a car and kinder to the phone; fewer when it is hot or nothing moves.
            val each = 1000L / com.drivemate.app.map.Heat.fps(engine.pace, engine.touched).coerceIn(5, 30)
            val spent = SystemClock.elapsedRealtime() - t0
            if (spent < each) Thread.sleep(each - spent)
        }
        overlay.release()
        engine.leave(this)
        EGL14.eglMakeCurrent(dpy, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
        EGL14.eglDestroySurface(dpy, win)
        EGL14.eglDestroyContext(dpy, ctx)
        EGL14.eglTerminate(dpy)
    }

    /** Road names, places and the speed: drawn with Android's text engine into a texture over the map. */
    private inner class Overlay {
        private var bitmap: Bitmap? = null
        private var tex = 0
        private var texFor: Bitmap? = null
        private var program = 0
        private val quad = ByteBuffer.allocateDirect(16 * 4).order(ByteOrder.nativeOrder()).asFloatBuffer()
            .put(floatArrayOf(-1f, -1f, 0f, 1f, 1f, -1f, 1f, 1f, -1f, 1f, 0f, 0f, 1f, 1f, 1f, 0f)).also { it.position(0) }
        private val text = Paint(Paint.ANTI_ALIAS_FLAG)
        private val halo = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeJoin = Paint.Join.ROUND }
        private val box = Paint(Paint.ANTI_ALIAS_FLAG)
        private val curved = com.drivemate.app.map.CurvedName()
        private val mark = RouteMarkers.Brush()
        private val free = Rect()
        private var canvas = Canvas()
        // The speed and the limit in figures: made anew only when they change.
        private var speed = -1
        private var speedText = ""
        private var limit = -1
        private var limitText = ""

        fun draw(l: MapEngine.Labels, density: Float) {
            val v = safe(free)
            val b = bitmap?.takeIf { it.width == width && it.height == height }
                ?: Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888).also { bitmap = it; canvas = Canvas(it) }
            b.eraseColor(Color.TRANSPARENT)
            val c = canvas
            val d = l.data
            val night = car.isDarkMode
            for (i in 0 until l.count) {
                val at = i * MapEngine.STRIDE
                val kind = d[at].toInt()
                val size = d[at + 4]
                val alpha = (d[at + 5] * 255).toInt().coerceIn(0, 255)
                if (kind >= RouteMarkers.CAMERA) {
                    RouteMarkers.draw(c, mark, kind, l.text(i), d[at + 1], d[at + 2], size, alpha, night)
                    continue
                }
                c.save()
                c.translate(d[at + 1], d[at + 2])
                c.rotate(Math.toDegrees(d[at + 3].toDouble()).toFloat())
                val s = l.text(i)
                text.textSize = size
                text.typeface = if (kind == 1) Typeface.DEFAULT else Typeface.DEFAULT_BOLD
                val w = text.measureText(s)
                if (kind == 3) {
                    RouteMarkers.junction(c, text, s, size, alpha)
                } else if (kind == 2) {
                    box.color = if (s.startsWith("M") || s.endsWith("(M)")) 0xFF0B3C9A.toInt() else 0xFF006B3F.toInt()
                    box.alpha = alpha
                    c.drawRoundRect(-w / 2 - size * 0.35f, -size * 0.72f, w / 2 + size * 0.35f, size * 0.5f, size * 0.25f, size * 0.25f, box)
                    text.color = if (box.color == 0xFF0B3C9A.toInt()) Color.WHITE else 0xFFFFD200.toInt()
                    text.alpha = alpha
                    c.drawText(s, -w / 2, size * 0.35f, text)
                } else {
                    halo.textSize = size
                    halo.typeface = text.typeface
                    halo.strokeWidth = size * 0.22f
                    halo.color = if (night) 0xFF08111F.toInt() else Color.WHITE
                    halo.alpha = alpha
                    text.color = if (night) 0xFFEAF1FF.toInt() else 0xFF1E2837.toInt()
                    text.alpha = alpha
                    curved.draw(c, s, w, size, d[at + 7], text, halo)
                }
                c.restore()
            }
            // Speed (and the limit) in the free area's bottom-left corner.
            val mph = speedMph
            val lim = limitMph
            if (mph >= 0 && !bare) {
                if (mph != speed) { speed = mph; speedText = "$mph" }
                if (lim != limit) { limit = lim; limitText = "$lim" }
                val x0 = (if (v.width() > 0) v.left else 0) + 12 * density
                val y1 = (if (v.height() > 0) v.bottom else height) - 12 * density
                val r = 26 * density
                var x = x0
                if (lim > 0) {
                    box.color = Color.WHITE
                    c.drawCircle(x + r, y1 - r, r, box)
                    box.color = 0xFFD32F2F.toInt()
                    box.style = Paint.Style.STROKE
                    box.strokeWidth = r * 0.22f
                    c.drawCircle(x + r, y1 - r, r * 0.88f, box)
                    box.style = Paint.Style.FILL
                    text.color = Color.BLACK
                    text.alpha = 255
                    text.typeface = Typeface.DEFAULT_BOLD
                    text.textSize = r * 0.95f
                    val tw = text.measureText(limitText)
                    c.drawText(limitText, x + r - tw / 2, y1 - r + r * 0.33f, text)
                    x += 2 * r + 8 * density
                }
                val over = lim > 0 && overLimit
                box.color = if (over) 0xFFD32F2F.toInt() else if (night) 0xE6152238.toInt() else 0xF2FFFFFF.toInt()
                c.drawRoundRect(x, y1 - 2 * r, x + 2.4f * r, y1, 12 * density, 12 * density, box)
                text.color = if (over || night) Color.WHITE else 0xFF1E2837.toInt()
                text.textSize = r * 0.9f
                val sw = text.measureText(speedText)
                c.drawText(speedText, x + 1.2f * r - sw / 2, y1 - r + r * 0.1f, text)
                text.textSize = r * 0.36f
                text.typeface = Typeface.DEFAULT
                val mw = text.measureText("mph")
                c.drawText("mph", x + 1.2f * r - mw / 2, y1 - r * 0.3f, text)
            }
            upload(b)
        }

        private fun upload(b: Bitmap) {
            if (program == 0) build()
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex)
            // The same room on the graphics chip each time: making it anew thirty times a second is what heats a phone.
            if (texFor !== b) { GLUtils.texImage2D(GLES30.GL_TEXTURE_2D, 0, b, 0); texFor = b } else GLUtils.texSubImage2D(GLES30.GL_TEXTURE_2D, 0, 0, 0, b)
            GLES30.glViewport(0, 0, width, height)
            GLES30.glEnable(GLES30.GL_BLEND)
            GLES30.glBlendFunc(GLES30.GL_ONE, GLES30.GL_ONE_MINUS_SRC_ALPHA) // bitmaps are premultiplied
            GLES30.glUseProgram(program)
            GLES30.glBindVertexArray(0)
            GLES30.glBindBuffer(GLES30.GL_ARRAY_BUFFER, 0)
            quad.position(0)
            GLES30.glVertexAttribPointer(0, 2, GLES30.GL_FLOAT, false, 16, quad)
            GLES30.glEnableVertexAttribArray(0)
            quad.position(2)
            GLES30.glVertexAttribPointer(1, 2, GLES30.GL_FLOAT, false, 16, quad)
            GLES30.glEnableVertexAttribArray(1)
            GLES30.glDrawArrays(GLES30.GL_TRIANGLE_STRIP, 0, 4)
            GLES30.glDisableVertexAttribArray(0)
            GLES30.glDisableVertexAttribArray(1)
        }

        private fun build() {
            fun shader(type: Int, src: String) = GLES30.glCreateShader(type).also {
                GLES30.glShaderSource(it, src)
                GLES30.glCompileShader(it)
            }
            val vs = shader(GLES30.GL_VERTEX_SHADER, "#version 300 es\nlayout(location=0) in vec2 p; layout(location=1) in vec2 t; out vec2 v; void main(){ v=t; gl_Position=vec4(p,0.0,1.0); }")
            val fs = shader(GLES30.GL_FRAGMENT_SHADER, "#version 300 es\nprecision mediump float; uniform sampler2D s; in vec2 v; out vec4 o; void main(){ o=texture(s,v); }")
            program = GLES30.glCreateProgram()
            GLES30.glAttachShader(program, vs)
            GLES30.glAttachShader(program, fs)
            GLES30.glLinkProgram(program)
            val t = IntArray(1)
            GLES30.glGenTextures(1, t, 0)
            tex = t[0]
            GLES30.glBindTexture(GLES30.GL_TEXTURE_2D, tex)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MIN_FILTER, GLES30.GL_LINEAR)
            GLES30.glTexParameteri(GLES30.GL_TEXTURE_2D, GLES30.GL_TEXTURE_MAG_FILTER, GLES30.GL_LINEAR)
        }

        fun release() {
            bitmap?.recycle()
        }
    }
}
