package com.drivemate.app.map

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.view.View
import android.view.MotionEvent
import android.view.GestureDetector
import android.view.ScaleGestureDetector
import android.os.SystemClock
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.Button
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.Alignment
import androidx.compose.ui.unit.dp
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.viewinterop.AndroidView
import com.drivemate.app.ui.theme.LocalDmColors
import kotlinx.coroutines.delay
import kotlin.math.*

@Composable
fun MapSurface(packs: MapPacks, lat: Double?, lon: Double?, bearing: Double = 0.0,
               route: DoubleArray = doubleArrayOf(), driving: Boolean = false, modifier: Modifier = Modifier) {
    val context=LocalContext.current
    val density=LocalDensity.current.density
    val colors=LocalDmColors.current
    val packState by packs.state.collectAsState()
    val loader=remember { OfflineMap(context) }
    var width by remember { mutableIntStateOf(1) };var height by remember { mutableIntStateOf(1) }
    val followCamera=MapCamera(lat?:51.4491,lon?:-2.5813,16.0+log2(density.toDouble()),
                         if(driving) bearing else 0.0,if(driving) 45.0 else 0.0,width,height,if(driving) .68 else .5)
    var browse by remember(driving) { mutableStateOf<MapCamera?>(null) }
    val camera=(browse?:followCamera).copy(width=width,height=height)
    var scene by remember { mutableStateOf(MapScene()) }
    // GPS moves the camera every update; tile requests are coalesced to the nearest ~100m cell.
    val cell=world(camera.lat,camera.lon).let { (it.first*262144).toInt() to (it.second*262144).toInt() }
    LaunchedEffect(cell,width,height,packState.revision,driving,(camera.bearing/15).toInt(),(camera.zoom*2).toInt()) {
        if(width>1&&height>1) {
            delay(80)
            scene=loader.load(packs.files(),camera,density)
        }
    }
    val night=colors.ground.toArgb()==com.drivemate.app.ui.theme.NightBlue.ground.toArgb()
    Box(modifier.onSizeChanged {width=it.width;height=it.height}) {
        AndroidView(factory={MapView(it)},modifier=Modifier.fillMaxSize(),update={
            it.onCamera={c -> browse=c}
            it.update(scene,camera,route,night,lat,lon,bearing,driving,browse==null)
        })
        Column(Modifier.align(Alignment.CenterEnd).padding(8.dp)) {
            Button(onClick={browse=camera.copy(zoom=(camera.zoom+1).coerceAtMost(21.0))},modifier=Modifier.semantics { contentDescription="Zoom in" }) {Text("+")}
            Button(onClick={browse=camera.copy(zoom=(camera.zoom-1).coerceAtLeast(3.0))},modifier=Modifier.semantics { contentDescription="Zoom out" }) {Text("−")}
            if(browse!=null) Button(onClick={browse=null}) {Text("Re-centre")}
        }
    }
}

/** Android's hardware Canvas is the drawing backend; all map decoding and perspective projection are native. */
class MapView(context: Context): View(context) {
    private val paint=Paint(Paint.ANTI_ALIAS_FLAG)
    private val path=Path()
    private var scene=MapScene()
    private var camera=MapCamera(51.4491,-2.5813,16.0)
    private var route=doubleArrayOf()
    private var night=true
    private var showCar=false
    private var vehicleLat=0.0
    private var vehicleLon=0.0
    private var vehicleHeading=0.0
    private var driving=false
    private var following=true
    private var renderCamera=camera
    private var pose: DoubleArray?=null
    private var lastFrame=0L
    private var xyz=doubleArrayOf()
    private var starts=intArrayOf()
    private var roofStarts=intArrayOf()
    private val density=resources.displayMetrics.density
    private val diagnostics=context.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE != 0 &&
        java.io.File(context.filesDir,"map-ci.pmtiles").isFile
    var onCamera: (MapCamera)->Unit = {}
    private val scale=ScaleGestureDetector(context,object: ScaleGestureDetector.SimpleOnScaleGestureListener() {
        override fun onScale(detector: ScaleGestureDetector): Boolean {
            onCamera(camera.copy(zoom=(camera.zoom+log2(detector.scaleFactor.toDouble())).coerceIn(3.0,21.0)))
            return true
        }
    })
    private val gestures=GestureDetector(context,object: GestureDetector.SimpleOnGestureListener() {
        override fun onDown(e: MotionEvent)=true
        override fun onScroll(e1: MotionEvent?,e2: MotionEvent,dx: Float,dy: Float): Boolean {
            if(scale.isInProgress) return true
            val p=MapEngine.pan(camera.lat,camera.lon,camera.zoom,camera.bearing,camera.pitch,width,height,camera.anchor,-dx.toDouble(),-dy.toDouble())
            onCamera(camera.copy(lat=p[0],lon=p[1]));return true
        }
        override fun onDoubleTap(e: MotionEvent): Boolean {onCamera(camera.copy(zoom=(camera.zoom+1).coerceAtMost(21.0)));return true}
    })
    override fun onTouchEvent(event: MotionEvent): Boolean {
        if(event.actionMasked==MotionEvent.ACTION_DOWN) parent?.requestDisallowInterceptTouchEvent(true)
        scale.onTouchEvent(event);gestures.onTouchEvent(event)
        if(event.actionMasked==MotionEvent.ACTION_UP||event.actionMasked==MotionEvent.ACTION_CANCEL) {
            parent?.requestDisallowInterceptTouchEvent(false)
            if(event.actionMasked==MotionEvent.ACTION_UP) performClick()
        }
        return true
    }
    override fun performClick(): Boolean {super.performClick();return true}
    fun update(s: MapScene,c: MapCamera,r: DoubleArray,dark: Boolean,lat: Double?,lon: Double?,heading: Double,drive: Boolean,follow: Boolean) {
        if(s!==scene) {
            scene=s
            starts=IntArray(s.features.size);roofStarts=IntArray(s.features.size){-1}
            val all=ArrayList<Double>()
            s.features.forEachIndexed { i,f ->
                starts[i]=all.size/3
                for(k in f.xy.indices step 2) {all.add(f.xy[k]);all.add(f.xy[k+1]);all.add(0.0)}
                if(f.kind==3&&f.heightM>0) {
                    roofStarts[i]=all.size/3
                    for(k in f.xy.indices step 2) {all.add(f.xy[k]);all.add(f.xy[k+1]);all.add(f.heightM)}
                }
            }
            xyz=all.toDoubleArray()
        }
        scene=s;camera=c;route=r;night=dark;showCar=lat!=null&&lon!=null;driving=drive;following=follow
        vehicleLat=lat?:0.0;vehicleLon=lon?:0.0;vehicleHeading=heading
        if(!drive||!follow) pose=doubleArrayOf(c.lat,c.lon,c.bearing)
        val detail=if(diagnostics) "; ${s.features.count { it.kind in 4..7 }} road shapes" else ""
        contentDescription="${s.message}$detail; ${if(dark) "Night" else "Day"} map"
        invalidate()
    }
    private fun color(day: Long,dark: Long)=(if(night) dark else day).toInt()
    private fun project(data: DoubleArray)=MapEngine.project(data,renderCamera.lat,renderCamera.lon,renderCamera.zoom,renderCamera.bearing,
                                                    renderCamera.pitch,width,height,renderCamera.anchor)
    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        canvas.drawColor(color(0xffdce6f1,0xff0d1b2e))
        if(width<2||height<2) return
        val now=SystemClock.elapsedRealtime()
        val target=doubleArrayOf(camera.lat,camera.lon,camera.bearing)
        val previous=pose?:target
        val next=if(driving&&following) MapEngine.smooth(previous,target,if(lastFrame==0L) 0.0 else (now-lastFrame).coerceAtMost(1000)/1000.0) else target
        pose=next;lastFrame=now
        renderCamera=camera.copy(lat=next[0],lon=next[1],bearing=next[2])
        if(abs(next[0]-target[0])>1e-9||abs(next[1]-target[1])>1e-9||abs(next[2]-target[2])>.01) postInvalidateDelayed(33)
        val screen=project(xyz)
        paint.strokeCap=Paint.Cap.ROUND;paint.strokeJoin=Paint.Join.ROUND
        scene.features.forEachIndexed { i,f ->
            if(f.kind>=9) return@forEachIndexed
            val start=starts[i]
            val area=f.type==3
            if(!makePath(f,screen,start,area)) return@forEachIndexed
            if(area) {
                paint.style=Paint.Style.FILL
                paint.color=when(f.kind) {
                    1->color(0xffcce3cd,0xff163735)
                    2->color(0xffabcfe5,0xff163b54)
                    3->color(0xffd0dce9,0xff15263e)
                    else->color(0xffdce6f1,0xff0d1b2e)
                }
                canvas.drawPath(path,paint)
                if(f.kind==3&&roofStarts[i]>=0&&driving) drawBuilding(canvas,f,screen,start,roofStarts[i])
            } else {
                val w=when(f.kind) {4->1f;5->4f;6->6f;7->8f;8->1.5f;else->2f}*density
                paint.style=Paint.Style.STROKE
                if(f.kind in 5..7) {
                    paint.color=color(0xffbbcbdc,0xff0a1424);paint.strokeWidth=w+2*density;canvas.drawPath(path,paint)
                }
                paint.strokeWidth=w
                paint.color=when(f.kind) {2->color(0xffabcfe5,0xff163b54);7->color(0xfff7e3b4,0xff466080);6->color(0xfff5f8fc,0xff304968);8->color(0xff9aa7b4,0xff4b5e74);else->color(0xfff6f8fb,0xff243b59)}
                if(f.tunnel) paint.alpha=130
                canvas.drawPath(path,paint);paint.alpha=255
            }
        }
        drawRoute(canvas)
        drawLabels(canvas,screen)
        if(showCar) drawCar(canvas)
        paint.style=Paint.Style.FILL;paint.textSize=10*density
        paint.color=color(0xff29415d,0xffa9bcd8)
        canvas.drawText("© OpenStreetMap contributors · ODbL",8*density,height-8*density,paint)
        if(scene.message!="Offline map") {
            paint.textSize=12*density
            val label=scene.message
            val labelWidth=paint.measureText(label)
            // Keep missing-coverage information below the driving turn card.
            val top=if(driving) height*.45f else 8*density
            paint.color=color(0xf2ffffff,0xf20f1e33)
            canvas.drawRoundRect(8*density,top,min(width-8*density,labelWidth+24*density),top+28*density,8*density,8*density,paint)
            paint.color=color(0xff29415d,0xffeaf1ff)
            canvas.drawText(label,16*density,top+19*density,paint)
        }
    }
    private fun makePath(f: MapFeature,p: FloatArray,start: Int,area: Boolean): Boolean {
        path.rewind();path.fillType=Path.FillType.EVEN_ODD
        var any=false
        f.parts.forEachIndexed { index,part ->
            val end=f.parts.getOrElse(index+1){f.xy.size/2}
            var open=false;var valid=true
            for(k in part until end) {
                val x=p[(start+k)*2];val y=p[(start+k)*2+1]
                if(!x.isFinite()||!y.isFinite()) {open=false;valid=false;continue}
                if(!open) path.moveTo(x,y) else path.lineTo(x,y)
                open=true;any=true
            }
            if(area&&valid) path.close()
            // Do not fill a clipped ring with a made-up closing edge.
            if(area&&!valid) {path.rewind();return false}
        }
        return any
    }
    private fun drawBuilding(canvas: Canvas,f: MapFeature,p: FloatArray,base: Int,roof: Int) {
        // Holes remain holes. Extrude only single-ring buildings, so courtyards are never filled.
        if(f.parts.size!=1) return
        val sides=Path()
        val n=f.xy.size/2
        for(k in 0 until n) {
            val next=(k+1)%n
            val ids=intArrayOf((base+k)*2,(base+next)*2,(roof+next)*2,(roof+k)*2)
            if(ids.any { !p[it].isFinite()||!p[it+1].isFinite() }) return
            ids.forEachIndexed { i,v -> if(i==0) sides.moveTo(p[v],p[v+1]) else sides.lineTo(p[v],p[v+1]) };sides.close()
        }
        paint.style=Paint.Style.FILL;paint.color=color(0xffb9c8d9,0xff102037);canvas.drawPath(sides,paint)
        if(makePath(f,p,roof,true)) {paint.color=color(0xffd6e1ed,0xff1a2e49);canvas.drawPath(path,paint)}
    }
    private fun drawRoute(canvas: Canvas) {
        if(route.size<4) return
        val points=DoubleArray(route.size/2*3)
        for(i in route.indices step 2) {
            val w=world(route[i],route[i+1]);val at=i/2*3;points[at]=w.first;points[at+1]=w.second
        }
        val p=project(points);path.rewind();var open=false
        for(i in p.indices step 2) {
            if(!p[i].isFinite()||!p[i+1].isFinite()) {open=false;continue}
            if(!open) path.moveTo(p[i],p[i+1]) else path.lineTo(p[i],p[i+1]);open=true
        }
        paint.style=Paint.Style.STROKE;paint.color=color(0xff17459d,0xff071322);paint.strokeWidth=12*density;canvas.drawPath(path,paint)
        paint.color=0xff3d8bff.toInt();paint.strokeWidth=8*density;canvas.drawPath(path,paint)
    }
    private fun drawLabels(canvas: Canvas,p: FloatArray) {
        val occupied=ArrayList<RectF>();val names=HashSet<String>()
        paint.textSize=11*density;paint.typeface=android.graphics.Typeface.DEFAULT_BOLD
        // Place and road-name layers only, bounded collision placement in screen coordinates.
        scene.features.forEachIndexed { index,f ->
            if(f.name.isEmpty()||f.kind<9||occupied.size>=30||!names.add(f.name)) return@forEachIndexed
            val i=(starts[index]+f.xy.size/4)*2
            val x=p[i];val y=p[i+1]
            val w=paint.measureText(f.name)
            val box=RectF(x-w/2-4*density,y-13*density,x+w/2+4*density,y+4*density)
            if(!x.isFinite()||!y.isFinite()||box.left<0||box.right>width||box.top<40*density||box.bottom>height-30*density||occupied.any {RectF.intersects(it,box)}) return@forEachIndexed
            if(showCar&&abs(x-width/2)<45*density&&abs(y-height*camera.anchor)<45*density) return@forEachIndexed
            occupied.add(box)
            paint.style=Paint.Style.STROKE;paint.strokeWidth=3*density;paint.color=color(0xffeaf1f8,0xff0d1b2e);canvas.drawText(f.name,x-w/2,y,paint)
            paint.style=Paint.Style.FILL;paint.color=color(0xff35506b,0xffa9bcd8);canvas.drawText(f.name,x-w/2,y,paint)
        }
        paint.typeface=android.graphics.Typeface.DEFAULT
    }
    private fun drawCar(canvas: Canvas) {
        // The car is the real target, not the smoothed camera centre (also correct while browsing away).
        val w=world(vehicleLat,vehicleLon)
        val projected=project(doubleArrayOf(w.first,w.second,0.0))
        val x=projected[0];val y=projected[1];val d=density
        if(!x.isFinite()||!y.isFinite()) return
        canvas.save();canvas.rotate((vehicleHeading-renderCamera.bearing).toFloat(),x,y)
        path.rewind();path.moveTo(x,y-17*d);path.lineTo(x-11*d,y+12*d);path.lineTo(x,y+7*d);path.lineTo(x+11*d,y+12*d);path.close()
        paint.style=Paint.Style.STROKE;paint.color=Color.WHITE;paint.strokeWidth=4*d;canvas.drawPath(path,paint)
        paint.style=Paint.Style.FILL;paint.color=0xff3d8bff.toInt();canvas.drawPath(path,paint)
        canvas.restore()
    }
}
