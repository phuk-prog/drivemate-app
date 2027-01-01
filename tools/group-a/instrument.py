"""Inject only observation hooks and a shell-restricted stationary test receiver into CI checkout."""
import json,hashlib,pathlib,shutil,argparse
P=pathlib.Path;ap=argparse.ArgumentParser();ap.add_argument('--root',default='.');a=ap.parse_args()
R=P(a.root);A=R/'app/src/main/java/com/drivemate/app';changed={}
def patch(name,pairs):
 p=A/name;s=p.read_text();o=s
 pos=s.index('\n');s=s[:pos+1]+'\nimport com.drivemate.app.benchmark.GroupA\n'+s[pos+1:]
 for before,after,*repeat in pairs:
  n=repeat[0] if repeat else 1
  if s.count(before)!=n:raise SystemExit(f"Anchor mismatch {name}: {before!r}, expected {n}, got {s.count(before)}")
  s=s.replace(before,after)
 p.write_text(s);changed[name]={'before':hashlib.sha256(o.encode()).hexdigest(),'after':hashlib.sha256(s.encode()).hexdigest()}
patch('MainActivity.kt',[
 ('    override fun onStart() {','    override fun onResume() { super.onResume(); GroupA.lifecycle("activity_resume") }\n    override fun onWindowFocusChanged(hasFocus: Boolean) { super.onWindowFocusChanged(hasFocus); GroupA.focus(hasFocus) }\n    override fun onStart() {'),
 ('        super.onStart()\n','        super.onStart()\n        GroupA.lifecycle("activity_start")\n'),
 ('    override fun onStop() {\n','    override fun onStop() {\n        GroupA.lifecycle("activity_stop")\n'),
 ('        super.onCreate(savedInstanceState)\n','        super.onCreate(savedInstanceState)\n        GroupA.attach(this)\n'),
])
patch('MainScreens.kt',[
 ('        androidx.compose.runtime.SideEffect {\n            androidx.core.view.WindowCompat','        androidx.compose.runtime.SideEffect { GroupA.screen(if (drive != null) "Drive" else screen.name) }\n        androidx.compose.runtime.SideEffect {\n            androidx.core.view.WindowCompat'),
])
patch('MainPlaces.kt',[
 ('    val dataReady = dataReady()\n    HomeScreen(','    val dataReady = dataReady()\n    androidx.compose.runtime.SideEffect { GroupA.homeReady(dataReady && allowed) }\n    HomeScreen('),
 ('onSearch = { said = ""; screen = Screen.Search }','onSearch = { GroupA.event("ui_action", "target" to "Search"); said = ""; screen = Screen.Search }',2),
 ('onSettings = { rare = false; settingsPart = null; screen = Screen.Settings }','onSettings = { GroupA.event("ui_action", "target" to "Settings"); rare = false; settingsPart = null; screen = Screen.Settings }'),
 ('        onPick = { p ->\n','        onPick = { p ->\n            GroupA.event("search_pick", "name" to p.name)\n'),
])
patch('ui/SearchScreen.kt',[
 ('    val c = LocalDmColors.current\n    var text by remember { mutableStateOf(start) }','    val c = LocalDmColors.current\n    var text by remember { mutableStateOf(start) }\n    androidx.compose.runtime.SideEffect { GroupA.searchState(text) }'),
 ('value = text, onValueChange = { text = it }, singleLine = true','value = text, onValueChange = { GroupA.query(it); text = it }, singleLine = true'),
 ('        results = found\n        onlineResults = emptyList()','        results = found\n        GroupA.results(text, found.size)\n        onlineResults = emptyList()'),
])
patch('routing/RoutingController.kt',[
 ('        planJob?.cancel()\n        _preview.value?.plan?.close()\n        val from =','        GroupA.event("preview_requested")\n        planJob?.cancel()\n        _preview.value?.plan?.close()\n        val from ='),
 ('            if (_preview.value === asked) _preview.value = result else {','            if (_preview.value === asked) { _preview.value = result; GroupA.event("preview_ready", "ok" to (result.plan != null), "options" to (result.plan?.options?.size ?: 0)) } else {')
])
patch('map/MapEngine.kt',[
 ('fun setLook(look: Look) = nativeSetTheme(handle, look.ordinal)','fun setLook(look: Look) { GroupA.markMap("style", look.name); nativeSetTheme(handle, look.ordinal) }'),
 ('fun setRoute(latLon: DoubleArray?) = nativeSetRoute(handle, latLon)','fun setRoute(latLon: DoubleArray?) { if (latLon != null) GroupA.markMap("route_redraw", (latLon.size/2).toString()); nativeSetRoute(handle, latLon) }'),
 ('        if (s <= n) nativeShowBox','        if (s <= n) GroupA.markMap("overview")\n        if (s <= n) nativeShowBox'),
])
patch('map/MapSurface.kt',[
 ('        FrameStats.frame(System.nanoTime())','        val __aStart=GroupA.now()\n        FrameStats.frame(System.nanoTime())'),
 ('        overlay.swap.filled()\n        overlay.refresh()','        overlay.swap.filled()\n        overlay.refresh()\n        GroupA.mapFrame(__aStart)'),
])
manifest=R/'app/src/debug/AndroidManifest.xml';manifest.parent.mkdir(parents=True,exist_ok=True);assert not manifest.exists()
manifest.write_text('<manifest xmlns:android="http://schemas.android.com/apk/res/android"><application><receiver android:name="com.drivemate.app.benchmark.GroupAReceiver" android:exported="true" android:permission="android.permission.DUMP"/></application></manifest>\n')
dest=A/'benchmark/GroupA.kt';dest.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(P(__file__).with_name('GroupA.kt'),dest)
e=R/'evidence';e.mkdir(exist_ok=True);(e/'instrumentation.json').write_text(json.dumps(changed,indent=2))
print("Group A checked anchors:",len(changed))
