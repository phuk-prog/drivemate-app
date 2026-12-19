package com.drivemate.app.map

import android.content.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import kotlin.coroutines.coroutineContext
import kotlin.math.*

data class MapCamera(val lat: Double, val lon: Double, val zoom: Double, val bearing: Double = 0.0,
                     val pitch: Double = 45.0, val width: Int = 1, val height: Int = 1, val anchor: Double = .72)
data class MapScene(val features: List<MapFeature> = emptyList(), val message: String = "Download this region for offline maps")

/** All disk reads and tile decoding run on IO. Map scenes are immutable snapshots owned by the screen. */
class OfflineMap(private val context: Context) {
    private data class Cached(val features: List<MapFeature>, val points: Int)
    private val cache = LinkedHashMap<String,Cached>(32,.75f,true)
    private var cachedPoints = 0
    // A map screen serialises loads through its LaunchedEffect; synchronization also protects overlapping screen lifetimes.
    suspend fun load(files: List<File>, camera: MapCamera, density: Float): MapScene = withContext(Dispatchers.IO) {
        coroutineContext.ensureActive()
        synchronized(this@OfflineMap) { loadBlocking(files,camera,density) }
    }
    private fun loadBlocking(files: List<File>, c: MapCamera, density: Float): MapScene {
        if(c.width<2||c.height<2) return MapScene()
        val archives = mutableListOf<Pair<String,MapArchive>>()
        var failed = false
        try {
            for(f in files) try { archives += f.path to MapArchive(f) } catch(e: IOException) {failed=true}
            // An installed test fixture is supplied only by the emulator test, never by a production download.
            if(archives.isEmpty()) return MapScene(message = if(failed) "Map file could not be opened" else "Download this region for offline maps")
            val source = archives.map { it.second.reader.header() }.filter {
                c.lat in it.minLat..it.maxLat && c.lon in it.minLon..it.maxLon
            }.maxByOrNull { it.maxZoom } ?: return MapScene(message="No downloaded map covers this area")
            var z=min(source.maxZoom, max(source.minZoom, floor(c.zoom-log2(density.toDouble())).toInt()))
            while(true) {
                val cover=MapEngine.cover(c.lat,c.lon,c.zoom,c.bearing,c.pitch,c.width,c.height,c.anchor,z)
                val features=ArrayList<MapFeature>();var missing=0;var points=0
                for(i in cover.indices step 3) {
                    if(Thread.currentThread().isInterrupted) throw IOException("Map load cancelled")
                    val tz=cover[i];val x=cover[i+1];val y=cover[i+2]
                    var tile: Array<MapFeature>?=null
                    for((path,a) in archives.sortedByDescending { it.second.reader.header().maxZoom }) {
                        val h=a.reader.header();if(tz !in h.minZoom..h.maxZoom) continue
                        val key="$path:${File(path).length()}:$tz/$x/$y"
                        val cached=cache[key]
                        if(cached!=null) {tile=cached.features.toTypedArray();break}
                        try {
                            val raw=a.reader.tile(tz,x,y) ?: continue
                            tile=MapEngine.decode(raw,tz,x,y)
                            val p=tile.sumOf {it.xy.size/2}
                            while(cache.isNotEmpty()&&(cache.size>=36||cachedPoints+p>180000)) {
                                val first=cache.entries.iterator();val old=first.next();cachedPoints-=old.value.points;first.remove()
                            }
                            if(p<=180000) {cache[key]=Cached(tile.toList(),p);cachedPoints+=p}
                            break
                        }catch(e: IOException) {failed=true}
                    }
                    if(tile==null) missing++ else {features.addAll(tile);points+=tile.sumOf {it.xy.size/2}}
                }
                // Lower detail for the entire viewport, rather than dropping arbitrary roads at a memory limit.
                if(points>120000&&z>source.minZoom) {z--;continue}
                if(points>180000) return MapScene(message="This view exceeds the map detail budget; zoom in")
                val sorted=features.sortedBy { if(it.bridge) 100+it.kind else it.kind }
                val message=when {
                    failed -> "Some map data could not be read"
                    missing>0 -> "Map coverage incomplete here"
                    source.maxZoom<=6 -> "Overview map · download this region for street detail"
                    else -> "Offline map"
                }
                return MapScene(sorted,message)
            }
            @Suppress("UNREACHABLE_CODE") MapScene()
        } finally {archives.forEach { it.second.close() }}
    }
}

fun world(lat: Double, lon: Double): Pair<Double,Double> {
    val r=Math.toRadians(lat.coerceIn(-85.05112878,85.05112878))
    return (lon+180)/360 to (1-asinh(tan(r))/Math.PI)/2
}
