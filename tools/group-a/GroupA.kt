package com.drivemate.app.benchmark

import android.app.Activity
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.util.Log
import android.view.FrameMetrics
import android.view.ViewTreeObserver
import org.json.JSONObject
import java.lang.ref.WeakReference
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ConcurrentLinkedQueue

/** Benchmark-only observer; never shipped and never starts navigation. */
object GroupA {
    private data class Mark(val kind:String,val value:String,val ns:Long)
    private data class Draw(val mark:Mark,val ns:Long,val mono:Long,val activity:Int)
    private val pending=ConcurrentHashMap<String,Mark>()
    private val mapPending=ConcurrentHashMap<String,Mark>()
    private val draws=ConcurrentLinkedQueue<Draw>()
    @Volatile private var screen=""
    @Volatile private var searchText=""
    @Volatile private var ready=false
    @Volatile var activity:WeakReference<Activity>?=null
    private var fullyDrawn=false
    private var id=0
    fun now()=SystemClock.elapsedRealtimeNanos()
    fun event(kind:String,vararg fields:Pair<String,Any?>) {
        try {
            val j=JSONObject().put("event",kind).put("ns",now()).put("activity",id)
            for((k,v) in fields) j.put(k,v ?: JSONObject.NULL)
            Log.i("DM_A",j.toString())
        } catch(_:Exception) {}
    }
    fun attach(a:Activity) {
        id+=1; activity=WeakReference(a);screen="";searchText="";ready=false;fullyDrawn=false
        pending.clear();draws.clear()
        val myId=id
        event("activity_create")
        val view=a.window.decorView
        view.viewTreeObserver.addOnDrawListener(object: ViewTreeObserver.OnDrawListener {
            override fun onDraw() {
                if(myId!=id)return
                val t=now();val mono=System.nanoTime()
                for((key,value) in pending.entries.toList()) {
                    if(pending.remove(key,value)) {
                        draws.add(Draw(value,t,mono,myId))
                        event("window_draw","kind" to value.kind,"value" to value.value,"source_ns" to value.ns,"draw_ns" to t)
                    }
                }
                if(!fullyDrawn && ready && screen=="Home") {
                    fullyDrawn=true
                    val m=Mark("home_ready","Home",t)
                    draws.add(Draw(m,t,mono,myId))
                    event("home_ready_draw","draw_ns" to t)
                    view.post { if(myId==id) a.reportFullyDrawn() }
                }
            }
        })
        a.window.addOnFrameMetricsAvailableListener({_,fm,drop ->
            if(myId==id) {
                val end=fm.getMetric(FrameMetrics.INTENDED_VSYNC_TIMESTAMP)+fm.getMetric(FrameMetrics.TOTAL_DURATION)
                val elapsed=now();val mono=System.nanoTime()
                for(d in draws.toList()) if(d.activity==myId && end>=d.mono && end<=mono+100_000_000L && draws.remove(d)) {
                    val frameNs=elapsed+(end-mono)
                    event("window_frame","kind" to d.mark.kind,"value" to d.mark.value,
                        "source_ns" to d.mark.ns,"draw_ns" to d.ns,"frame_ns" to frameNs,"duration_ns" to fm.getMetric(FrameMetrics.TOTAL_DURATION),"dropped" to drop)
                }
            }
        },Handler(Looper.getMainLooper()))
    }
    fun lifecycle(name:String) {
        event(name,"screen" to screen)
        if(name=="activity_resume") pending["resume"]=Mark("resume",screen,now())
    }
    fun focus(hasFocus:Boolean) { if(hasFocus)event("window_focus","screen" to screen) }
    fun screen(name:String) {
        if(name!=screen) {
            screen=name
            event("screen_state","screen" to name)
            pending["screen"]=Mark("screen",name,now())
        }
    }
    fun homeReady(value:Boolean) {
        if(value!=ready) { ready=value;event("home_data_ready","ready" to value) }
    }
    fun query(q:String) { event("query_input","query" to q) }
    fun searchState(q:String) {
        if(q!=searchText){searchText=q;event("search_state","query" to q)}
    }
    fun results(q:String,count:Int) {
        event("result_publish","query" to q,"count" to count)
        if(count>0) pending["result"]=Mark("results",q,now())
    }
    fun markMap(kind:String,value:String="") {
        val t=now();mapPending[kind]=Mark(kind,value,t)
        event("map_request","kind" to kind,"value" to value)
    }
    fun mapFrame(start:Long) {
        val end=now()
        for((key,m) in mapPending.entries.toList()) if(m.ns<=start && mapPending.remove(key,m)) {
            event("map_frame","kind" to key,"value" to m.value,"request_ns" to m.ns,"frame_ns" to end,"ms" to (end-m.ns)/1e6)
        }
    }
}
class GroupAReceiver:BroadcastReceiver() {
    override fun onReceive(context:Context,intent:Intent) {
        val a=GroupA.activity?.get()
        when(intent.getStringExtra("mode")){
            "finish"->{GroupA.event("finish_requested"); a?.finish()}
            "recreate"->{GroupA.event("recreate_requested");a?.recreate()}
            "style"->{
                val app=context.applicationContext as com.drivemate.app.DriveMateApp
                GroupA.event("style_action")
                app.settings.update { v -> v.copy(theme=if(v.theme==com.drivemate.app.ui.theme.ThemeChoice.Night) com.drivemate.app.ui.theme.ThemeChoice.Day else com.drivemate.app.ui.theme.ThemeChoice.Night) }
            }
        }
    }
}
