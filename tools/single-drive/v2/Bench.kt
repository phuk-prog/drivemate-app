package com.drivemate.app.benchmark

import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.os.SystemClock
import android.util.Log
import com.drivemate.app.engine.*
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.*

/** Compiled into the isolated benchmark APK only. Never into the shipped app. */
object Bench {
    private lateinit var directory: File
    @Volatile var activity: WeakReference<Activity>? = null
    @Volatile private var lastScreen = ""
    @Volatile private var inDrive = false
    private val pending = ConcurrentHashMap<String,Long>()
    private var lastFrame = 0L
    private var routeIndex = 0

    fun init(context: Context) {
        directory = File(context.filesDir,"benchmark").apply { mkdirs() }
        event("app_create")
    }
    fun now(): Long = SystemClock.elapsedRealtimeNanos()
    private fun safe(v: Any?): Any = when(v) {
        null -> JSONObject.NULL
        is Double -> if (v.isFinite()) v else JSONObject.NULL
        is Float -> if (v.isFinite()) v else JSONObject.NULL
        else -> v
    }
    fun event(kind: String, vararg fields: Pair<String,Any?>) {
        try {
            val j=JSONObject().put("event",kind).put("ns",now())
            for ((k,v) in fields) j.put(k,safe(v))
            Log.i("DM_BENCH",j.toString())
        } catch (_: Exception) { }
    }
    fun <T> timed(kind:String, work:()->T):T {
        val t=now()
        try { return work() } finally {
            event(kind,"start_ns" to t,"ms" to (now()-t)/1e6)
        }
    }
    fun screen(name:String,active:Boolean) {
        val k=if (active) "Drive" else name
        if(lastScreen!=k) { lastScreen=k; event("screen_committed","screen" to k) }
    }
    fun drive(active:Boolean) {
        inDrive=active
        event("drive_state","active" to active)
    }
    @Synchronized fun route(points:DoubleArray,steps:List<Navigation.Step>) {
        if(!::directory.isInitialized) return
        val seq=++routeIndex
        try {
            val s=JSONArray()
            steps.forEach { step -> s.put(JSONObject().put("type",step.type.name).put("text",step.text).put("exit",step.roundaboutExit).put("at",step.atM).put("turn",step.turnDeg).put("road",step.road).put("lanes",JSONArray(step.laneArrows)).put("lane_use",JSONArray(step.laneUse))) }
            val j=JSONObject().put("seq",seq).put("ns",now()).put("points",JSONArray(points.toList())).put("steps",s)
            File(directory,"route-$seq.json").writeText(j.toString())
            event("route_snapshot","seq" to seq,"points" to points.size/2,"steps" to steps.size)
        } catch(e:Exception) { event("snapshot_error","error" to e.toString()) }
    }
    fun mark(kind:String) { pending[kind]=now() }
    fun frame(start:Long) {
        val end=now()
        if(inDrive || lastFrame==0L) event("map_frame","duration_ms" to (end-start)/1e6,"interval_ms" to if(lastFrame==0L) 0.0 else (end-lastFrame)/1e6)
        lastFrame=end
        for ((k,v) in pending.entries.toList()) if(v<=start && pending.remove(k,v))
            event("map_response","kind" to k,"start_ns" to v,"ms" to (end-v)/1e6)
    }
}

/** Debug APK only. The receiver does not start a navigation session. */
class ProbeReceiver : BroadcastReceiver() {
    private companion object { val running=AtomicBoolean(false) }
    override fun onReceive(context:Context,intent:Intent) {
        val mode=intent.getStringExtra("mode")
        val app=context.applicationContext as? com.drivemate.app.DriveMateApp
        if(mode=="pan" && app!=null) { app.phoneMap.gesture(160f,200f,45f,0f,1f); return }
        if(mode=="zoom" && app!=null) { app.phoneMap.gesture(160f,200f,0f,0f,1.2f); return }
        if(mode=="recenter" && app!=null) { Bench.mark("camera"); app.phoneMap.recentre(); return }
        if(mode=="style" && app!=null) { Bench.mark("style_request"); app.settings.update { v -> v.copy(theme=com.drivemate.app.ui.theme.ThemeChoice.entries.last { it != v.theme }) }; return }
        if(mode=="finish") {
            Bench.activity?.get()?.finish(); return
        }
        if(intent.getStringExtra("mode")!="probe" || !running.compareAndSet(false,true)) return
        Thread({
            try { Probe.run(context.applicationContext) }
            catch(e:Throwable) { Bench.event("probe_error","error" to e.toString()) }
            finally { Bench.event("probe_done"); running.set(false) }
        },"FreshBenchmarkProbe").start()
    }
}

private object Probe {
    private val mk=doubleArrayOf(52.047024,-0.772026)
    private val dst=doubleArrayOf(52.051805,-0.753755)
    private val oxford=doubleArrayOf(51.7520,-1.2577)
    private val edinburgh=doubleArrayOf(55.9533,-3.1883)
    private val longFrom=doubleArrayOf(50.1186,-5.5371)
    private val longTo=doubleArrayOf(57.4778,-4.2247)
    private fun ms(t:Long)=(Bench.now()-t)/1e6
    private fun sample(id:String,t:Long,ok:Boolean,detail:String,more:Double?=null) {
        Bench.event("probe_sample","id" to id,"ms" to ms(t),"ok" to ok,"detail" to detail,"value" to more)
    }

    fun run(context:Context) {
        Bench.event("probe_start")
        val coreFile=File(context.filesDir,"routing").walkTopDown().first { it.name=="uk.dmcore" }
        val searchFile=File(context.filesDir,"search").walkTopDown().first { it.name=="uk.dmsearch" }
        // Open fresh handles, then measure operations; setup is separately observable.
        RoutingCore.open(coreFile.path).use { core ->
            WayDetails.open(File(coreFile.parentFile,"uk.dmcore.ways").path).use { ways ->
                fun plan(id:String,from:DoubleArray,to:DoubleArray,stops:DoubleArray=DoubleArray(0),repeat:Int=1) {
                    for(n in 0 until repeat) {
                        val t=Bench.now()
                        try {
                            Planner.plan(core,ways,from[0],from[1],to[0],to[1],Double.NaN,0,TripConditions(),stops).use { p ->
                                val option=p.options.firstOrNull()
                                val ok=option!=null && option.metres>0 && option.points.size>=4
                                sample(id,t,ok,"sample=${n+1}; options=${p.options.size}; metres=${option?.metres}; points=${option?.points?.size}")
                                if(id=="2.01") Bench.event("probe_options","count" to p.options.size,"ms" to ms(t),"ok" to ok)
                            }
                        } catch(e:Throwable) { sample(id,t,false,e.toString()) }
                    }
                }
                plan("2.01",mk,dst,repeat=3)
                plan("2.02",mk,oxford)
                plan("2.03",mk,edinburgh)
                plan("2.04",longFrom,longTo)
                plan("2.06",mk,dst,doubleArrayOf(52.051,-0.766))
                plan("2.08",mk,dst,doubleArrayOf(52.049,-0.760))
                plan("2.07",mk,dst)
                plan("2.11",mk,dst)
                // Isolated stationary navigation object for synthetic fault/incident processing, not an app journey.
                try {
                    Planner.plan(core,ways,mk[0],mk[1],dst[0],dst[1],Double.NaN,0).use { p ->
                        Navigation(core,ways).use { nav ->
                            nav.startWith(p,0,0)
                            val before=nav.routePoints()
                            val t=Bench.now()
                            val success=nav.replan(0.0,0.0,Double.NaN)
                            sample("11.03",t,!success && before.contentEquals(nav.routePoints()),"invalid outside-map replan rejected and old route retained")
                            val pos=GpsFilter.Estimate(before[0],before[1],0.0,0.0,3.0,false,1000.0)
                            nav.update(pos)
                            val t2=Bench.now()
                            nav.setIncidents(doubleArrayOf(70.0,140.0,1.0,1.0,45.0))
                            val state=nav.update(pos.copy(tSeconds=1001.0))
                            sample("9.08",t2,state.roadClosed || state.trouble.isNotBlank(),"synthetic closure on route; roadClosed=${state.roadClosed}; trouble=${state.trouble}")
                        }
                    }
                } catch(e:Throwable) { Bench.event("fault_probe_error","error" to e.toString()) }
            }
        }
        Search().use { search ->
            search.add(searchFile.path)
            fun query(id:String,q:String,expect:String,lat:Double=mk[0],lon:Double=mk[1],exactAddress:Boolean=false):List<Search.Result> {
                val t=Bench.now()
                try {
                    val a=search.query(q,lat,lon,25)
                    val elapsed=ms(t)
                    val matched=a.take(3).any { it.name.replace(" ","").contains(expect.replace(" ",""),ignoreCase=true) && (!exactAddress || it.kind==Search.Kind.Address) }
                    Bench.event("search_probe","id" to id,"query" to q,"expected" to expect,"ms" to elapsed,"ok" to a.isNotEmpty(),"top3_match" to matched,
                        "results" to JSONArray(a.take(5).map { "${it.kind}:${it.name}:${it.area}" }))
                    return a
                } catch(e:Throwable) { sample(id,t,false,e.toString()); return emptyList() }
            }
            query("8.03","Milton Keynes","Milton Keynes")
            query("8.03","Milton Keynes","Milton Keynes")
            query("8.04","MK9 3ES","MK9 3ES")
            query("8.04","SW1A 1AA","SW1A 1AA",51.501,-0.141)
            query("8.05","10 Downing Street","10 Downing Street",51.503,-0.128,true)
            query("8.11","10 Downing Street","10 Downing Street",51.503,-0.128,true)
            query("8.10","Oxford","Oxford",51.752,-1.258)
            query("8.10","Milton Keynes","Milton Keynes")
            query("8.10","Edinburgh","Edinburgh",55.953,-3.188)
            query("8.12","Miltom Keynes","Milton Keynes")
            query("8.12","Oxfrod","Oxford",51.752,-1.258)
            query("8.12","Edinbrugh","Edinburgh",55.953,-3.188)
            query("8.09","Milton Keynes","Milton Keynes")
            var t=Bench.now()
            val place=search.nearestPlace(mk[0],mk[1]);sample("8.06",t,place.isNotBlank(),place)
            t=Bench.now();val nearby=search.nearby(listOf("Petrol station","Car park"),mk[0],mk[1],10000.0,20)
            sample("8.07",t,nearby.isNotEmpty(),"results=${nearby.size}")
        }
        // Controlled mathematical inputs to the GPS filter; no second simulated navigation drive.
        for(hz in listOf(1,5,10)) {
            GpsFilter().use { g ->
                val t0=Bench.now();val n=hz*60;var accepted=0;var heading=0.0;var speed=0.0;var errors=0
                val referenceSpeed=12.0
                for(i in 0 until n) {
                    val t=1000.0+i.toDouble()/hz
                    val lat=52.0+(i.toDouble()/hz*referenceSpeed)/111195.0
                    val e=g.update(t,lat,-0.76,3.0,referenceSpeed,0.0)
                    if(e.lat.isFinite() && e.tSeconds.isFinite()) accepted++
                    if(i>=hz*10) {
                        if(e.headingDeg.isFinite()) heading=max(heading,min(abs(e.headingDeg),abs(360-e.headingDeg))) else errors++
                        if(e.speedMps.isFinite()) speed=max(speed,abs(e.speedMps-referenceSpeed)*2.236936) else errors++
                    }
                }
                Bench.event("gps_capacity","hz" to hz,"input_count" to n,"output_count" to accepted,"logical_seconds" to 60,"wall_ms" to ms(t0),"heading_error_deg" to heading,"speed_error_mph" to speed,"nonfinite" to errors)
                // Impossible teleport while travelling north, with claimed high accuracy.
                val t=1060.0;val expected=52.0+60*referenceSpeed/111195.0
                val st=Bench.now();val out=g.update(t,expected+0.5,-0.76,3.0,12.0,0.0)
                val acceptedBad=abs(out.lat-(expected+0.5))<0.01
                Bench.event("gps_outlier","hz" to hz,"ms" to ms(st),"rejected" to !acceptedBad,"lat" to out.lat,"reference_lat" to expected)
                val invT=Bench.now()
                val invalid=g.update(t+0.01,Double.NaN,-0.76,3.0,12.0,0.0)
                Bench.event("invalid_gps","hz" to hz,"ms" to ms(invT),"rejected" to (invalid.lat.isFinite() && abs(invalid.lat-out.lat)<0.00001))
                var lost:Double?=null
                for(k in 1..20) { val e=g.predict(t+k*0.5); if(lost==null && e.coasting)lost=k*0.5 }
                Bench.event("gps_stale_probe","hz" to hz,"coasting_after_s" to lost)
            }
        }
        for (hz in listOf(1,10)) {
            GpsFilter().use { g ->
                val st=Bench.now();val n=hz*3600;var good=0
                for(i in 0 until n) {
                    val e=g.update(2000.0+i.toDouble()/hz,52.0+(i.toDouble()/hz*12)/111195.0,-0.76,3.0,12.0,0.0)
                    if(e.lat.isFinite() && e.tSeconds.isFinite()) good++
                }
                Bench.event("gps_hour_capacity","hz" to hz,"input_count" to n,"output_count" to good,"logical_seconds" to 3600,"wall_ms" to ms(st))
            }
        }
    }
}
