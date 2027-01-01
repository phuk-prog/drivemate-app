"""Patch transient CI checkout only, using exact anchors from the pinned app.
The branch contains this injector, not modified production source.
"""
import argparse,pathlib,shutil,json,hashlib
P=pathlib.Path
ap=argparse.ArgumentParser();ap.add_argument("--root",default=".");a=ap.parse_args()
ROOT=P(a.root);APP=ROOT/"app/src/main/java/com/drivemate/app"
changes={}
def patch(path,pairs,kt=True):
    f=(APP/path if kt else ROOT/path)
    s=f.read_text(); original=s
    if kt:
        line=s.index("\n");s=s[:line+1]+"\nimport com.drivemate.app.benchmark.Bench\n"+s[line+1:]
    for old,new,*n in pairs:
        expected=n[0] if n else 1
        count=s.count(old)
        if count!=expected:raise SystemExit(f"Anchor mismatch {path}: expected {expected}, got {count}: {old[:100]!r}")
        s=s.replace(old,new)
    f.write_text(s)
    changes[str(f.relative_to(ROOT))]={"original_sha256":hashlib.sha256(original.encode()).hexdigest(),"instrumented_sha256":hashlib.sha256(s.encode()).hexdigest()}
patch("DriveMateApp.kt",[
("        super.onCreate()\n        com.drivemate.app.data.CrashLog.install","        super.onCreate()\n        Bench.init(this)\n        com.drivemate.app.data.CrashLog.install"),
("            routing.drive.collect { d ->\n                gps.feelMotion","            routing.drive.collect { d ->\n                Bench.drive(d != null)\n                gps.feelMotion"),
])
patch("MainActivity.kt",[
("        super.onStart()\n        app.onScreen.value","        super.onStart()\n        Bench.event(\"activity_start\")\n        app.onScreen.value"),
("    override fun onCreate(savedInstanceState: Bundle?) {\n        super.onCreate(savedInstanceState)","    override fun onResume() { super.onResume(); Bench.event(\"activity_resume\") }\n\n    override fun onWindowFocusChanged(hasFocus: Boolean) { super.onWindowFocusChanged(hasFocus); if (hasFocus) Bench.event(\"window_focus\") }\n\n    override fun onCreate(savedInstanceState: Bundle?) {\n        super.onCreate(savedInstanceState)\n        Bench.activity = java.lang.ref.WeakReference<android.app.Activity>(this)\n        Bench.event(\"activity_create\")"),
])
patch("MainScreens.kt",[
("        val night = LocalDmColors.current.dark\n        androidx.compose.runtime.SideEffect {","        val night = LocalDmColors.current.dark\n        androidx.compose.runtime.SideEffect { Bench.screen(screen.name, drive != null) }\n        androidx.compose.runtime.SideEffect {"),
])
patch("MainPlaces.kt",[
('onSearch = { said = ""; screen = Screen.Search }','onSearch = { Bench.event("ui_action", "target" to "Search"); said = ""; screen = Screen.Search }',2),
('onSettings = { rare = false; settingsPart = null; screen = Screen.Settings }','onSettings = { Bench.event("ui_action", "target" to "Settings"); rare = false; settingsPart = null; screen = Screen.Settings }'),
('        onPick = { p ->\n','        onPick = { p ->\n            Bench.event("search_pick", "name" to p.name)\n'),
])
patch("MainPreview.kt",[
('        onGo = if (fromPlace != null) ({ fromPlace = null; wanted?.let { plan(it, p?.wayIn) } }) else ({\n            val to = p?.to','        onGo = if (fromPlace != null) ({ fromPlace = null; wanted?.let { plan(it, p?.wayIn) } }) else ({\n            Bench.event("go_action")\n            val to = p?.to'),
('            if (startError == null) {\n                to?.let(settings::addRecent)','            Bench.event("go_result", "error" to startError)\n            if (startError == null) {\n                to?.let(settings::addRecent)'),
])
patch("location/GpsSource.kt",[
("        recorder?.fix(loc)\n        val t = loc.elapsedRealtimeNanos / 1e9","        recorder?.fix(loc)\n        val __bt = Bench.now()\n        Bench.event(\"gps_received\", \"fix_ns\" to loc.elapsedRealtimeNanos, \"lat\" to loc.latitude, \"lon\" to loc.longitude, \"acc\" to loc.accuracy, \"speed\" to (if (loc.hasSpeed()) loc.speed else Float.NaN), \"bearing\" to (if (loc.hasBearing()) loc.bearing else Float.NaN))\n        val t = loc.elapsedRealtimeNanos / 1e9"),
("        if (lastFixT == null) stopRough()","        Bench.event(\"gps_filtered\", \"ms\" to (Bench.now()-__bt)/1e6, \"lat\" to est.lat, \"lon\" to est.lon, \"speed\" to est.speedMps, \"heading\" to est.headingDeg, \"track\" to est.track.name, \"fix_ns\" to loc.elapsedRealtimeNanos)\n        if (lastFixT == null) stopRough()"),
("        if (filter != null) return\n        filter = GpsFilter()","        if (filter != null) return\n        Bench.event(\"gps_source_started\")\n        filter = GpsFilter()"),
])
patch("routing/RoutingController.kt",[
("        planJob?.cancel()\n        _preview.value?.plan?.close()\n        val from =","        val __bt = Bench.now()\n        Bench.event(\"preview_requested\")\n        planJob?.cancel()\n        _preview.value?.plan?.close()\n        val from ="),
("            if (_preview.value === asked) _preview.value = result else {","            if (_preview.value === asked) { _preview.value = result; Bench.event(\"preview_ready\", \"ms\" to (Bench.now()-__bt)/1e6, \"ok\" to (result.plan != null), \"options\" to (result.plan?.options?.size ?: 0)) } else {"),
])
patch("engine/Planner.kt",[
("    val options: List<Option> = (0 until nativeCount(handle)).map { i ->","    val options: List<Option> = Bench.timed(\"route_decode\") { (0 until nativeCount(handle)).map { i ->"),
("    }\n\n    /** Every step of one of the routes","    } }\n\n    /** Every step of one of the routes"),
])
patch("routing/DriveController.kt",[
("        route = points\n        toMain { lateMarks","        route = points\n        Bench.route(points, navigation.steps)\n        toMain { lateMarks"),
("        val s = navigation.update(e)\n        if (closed)","        val __bt = Bench.now()\n        val s = navigation.update(e)\n        Bench.event(\"nav_state\", \"start_ns\" to __bt, \"update_ms\" to (Bench.now()-__bt)/1e6, \"t\" to e.tSeconds, \"lat\" to e.lat, \"lon\" to e.lon, \"slat\" to s.snappedLat, \"slon\" to s.snappedLon, \"speed\" to e.speedMps, \"heading\" to e.headingDeg, \"track\" to e.track.name, \"coasting\" to e.coasting, \"off\" to s.offRoute, \"on\" to s.onRoute, \"rerouted\" to s.rerouted, \"arrived\" to s.arrived, \"step\" to s.stepIndex, \"roundabout_exits\" to s.roundaboutExitsPassed, \"lane_stage\" to s.laneStage, \"wrongway\" to s.wrongWay, \"remaining_m\" to s.remainingM, \"eta_s\" to s.remainingS, \"road\" to s.roadName, \"say\" to org.json.JSONArray(s.say))\n        if (closed)"),
("        ) }\n    }\n\n    /** Location status from the GPS source.","        ) }\n        Bench.event(\"guidance_committed\", \"start_ns\" to __bt, \"ms\" to (Bench.now()-__bt)/1e6, \"rerouted\" to s.rerouted, \"arrived\" to s.arrived, \"step\" to s.stepIndex)\n    }\n\n    /** Location status from the GPS source."),
])
patch("ui/SearchScreen.kt",[
("    LaunchedEffect(text) {\n        if (text.trim()","    LaunchedEffect(text) {\n        val __bt = Bench.now()\n        if (text.trim()"),
("        results = found\n        onlineResults = emptyList()","        results = found\n        Bench.event(\"search_results\", \"query\" to text, \"ms\" to (Bench.now()-__bt)/1e6, \"count\" to found.size)\n        onlineResults = emptyList()"),
])
patch("voice/Voice.kt",[
("        asked?.invoke(text)","        Bench.event(\"voice_asked\", \"id\" to line.id, \"text\" to line.text)\n        asked?.invoke(text)"),
("private fun tell(line: Line, what: Fate) { if (line.text.isNotEmpty()) fate?.invoke(line.text, what) }","private fun tell(line: Line, what: Fate) { if (line.text.isNotEmpty()) { Bench.event(\"voice_fate\", \"id\" to line.id, \"fate\" to what.name, \"text\" to line.text); fate?.invoke(line.text, what) } }"),
("if (it.id == utteranceId && made == null) fate?.invoke(it.text, Fate.Started)","if (it.id == utteranceId && made == null) { Bench.event(\"voice_fate\", \"id\" to it.id, \"fate\" to \"Started\", \"text\" to it.text); fate?.invoke(it.text, Fate.Started) }"),
])
patch("map/MapEngine.kt",[
("fun setLook(look: Look) = nativeSetTheme(handle, look.ordinal)","fun setLook(look: Look) { Bench.mark(\"style\"); nativeSetTheme(handle, look.ordinal) }"),
("fun setRoute(latLon: DoubleArray?) = nativeSetRoute(handle, latLon)","fun setRoute(latLon: DoubleArray?) { if (latLon != null) Bench.mark(\"route_redraw\"); nativeSetRoute(handle, latLon) }"),
("        nativeGesture(handle, x, y, dx, dy, scale)","        if (dx != 0f || dy != 0f) Bench.mark(\"pan\"); if (scale != 1f) Bench.mark(\"zoom\")\n        nativeGesture(handle, x, y, dx, dy, scale)"),
("        nativeUpdateCar(handle, tSeconds, lat, lon, speedMps","        Bench.mark(\"marker\")\n        nativeUpdateCar(handle, tSeconds, lat, lon, speedMps"),
("        if (s <= n) nativeShowBox","        if (s <= n) Bench.mark(\"overview\")\n        if (s <= n) nativeShowBox"),
])
patch("map/MapSurface.kt",[
("        engine.claim(this)\n    }","        Bench.mark(\"map_initial\")\n        engine.claim(this)\n    }"),
("        FrameStats.frame(System.nanoTime())","        val __bt=Bench.now()\n        FrameStats.frame(System.nanoTime())"),
("        overlay.swap.filled()\n        overlay.refresh()","        overlay.swap.filled()\n        overlay.refresh()\n        Bench.frame(__bt)"),
])
# Native spans are measured with CLOCK_BOOTTIME to line up with Kotlin elapsedRealtimeNanos.
NATIVE='''#ifdef __ANDROID__
#include <android/log.h>
#include <time.h>
namespace {
long long dm_bench_now() { timespec t{}; clock_gettime(CLOCK_BOOTTIME, &t); return (long long)t.tv_sec*1000000000LL+t.tv_nsec; }
struct DmBenchSpan { const char* name; long long start; explicit DmBenchSpan(const char* n):name(n),start(dm_bench_now()) {}
~DmBenchSpan() { auto end=dm_bench_now(); __android_log_print(ANDROID_LOG_INFO,"DM_BENCH","{\\"event\\":\\"%s\\",\\"start_ns\\":%lld,\\"ns\\":%lld,\\"ms\\":%.6f}",name,start,end,(end-start)/1e6); } };
}
#define DM_BENCH_SPAN(name) DmBenchSpan dm_bench_span(name)
#define DM_BENCH_EVENT(name) __android_log_print(ANDROID_LOG_INFO,"DM_BENCH","{\\"event\\":\\"%s\\",\\"ns\\":%lld}",name,dm_bench_now())
#else
#define DM_BENCH_SPAN(name) ((void)0)
#define DM_BENCH_EVENT(name) ((void)0)
#endif
'''
for path,anchor,label in [
("engine/src/navigator.cpp","bool Navigator::plan(LatLon from, double headingDeg, std::string* error, int liveEffort, double speedMps, bool mayTurn) {","native_reroute_plan"),
("engine/src/route_matcher.cpp","RouteMatch RouteMatcher::update(const GpsEstimate& est) {","native_map_match"),
("engine/src/map/pmtiles.cpp","bool PmTiles::tile(const TileKey& k, std::string* out) const {","local_tile_read")]:
    f=ROOT/path;s=f.read_text();assert s.count(anchor)==1
    original=s;s=NATIVE+s.replace(anchor,anchor+'\n  DM_BENCH_SPAN("'+label+'");',1)
    f.write_text(s);changes[path]={"original_sha256":hashlib.sha256(original.encode()).hexdigest(),"instrumented_sha256":hashlib.sha256(s.encode()).hexdigest()}
# Explicit detection and planning markers without modifying control flow.
p=ROOT/"engine/src/navigator_follow.cpp"
s=p.read_text();original=s
for old,new in [
("  if (!m.onRoute && !arrived_ && !turning) {","  if (!m.onRoute && !arrived_ && !turning) {\n    DM_BENCH_EVENT(\"off_detected\");"),
("    if (due) {","    if (due) {\n      DM_BENCH_EVENT(\"reroute_due\");"),
("        s.rerouted = true;","        s.rerouted = true;\n        DM_BENCH_EVENT(\"reroute_success\");")]:
    assert s.count(old)==1,old;s=s.replace(old,new)
s=NATIVE+s;p.write_text(s);changes[str(p.relative_to(ROOT))]={"original_sha256":hashlib.sha256(original.encode()).hexdigest(),"instrumented_sha256":hashlib.sha256(s.encode()).hexdigest()}
p=ROOT/"engine/src/navigator.cpp";s=p.read_text();old="  s.remainingM = std::max(0.0, line_->lengthM() - along);\n  s.remainingS = std::max(0.0, etaElapsedS_.back() - elapsedAt(along));"
assert s.count(old)==1;s=s.replace(old,"  { DM_BENCH_SPAN(\"eta_update\");\n"+old+"\n  }")
p.write_text(s);changes[str(p.relative_to(ROOT))]["instrumented_sha256"]=hashlib.sha256(s.encode()).hexdigest()
# Manifest is debug-only, restricted to shell callers holding DUMP.
manifest=ROOT/"app/src/debug/AndroidManifest.xml";manifest.parent.mkdir(parents=True,exist_ok=True)
assert not manifest.exists(), "Existing debug manifest requires reconciliation"
manifest.write_text('<manifest xmlns:android="http://schemas.android.com/apk/res/android"><application><receiver android:name="com.drivemate.app.benchmark.ProbeReceiver" android:exported="true" android:permission="android.permission.DUMP"/></application></manifest>\n')
dest=APP/"benchmark/Bench.kt";dest.parent.mkdir(parents=True,exist_ok=True)
shutil.copyfile(P(__file__).with_name("Bench.kt"),dest)
e=ROOT/"evidence";e.mkdir(exist_ok=True);(e/"instrumentation.json").write_text(json.dumps(changes,indent=2))
print("Verified all instrumentation anchors; benchmark-only CI checkout changes:",len(changes))
