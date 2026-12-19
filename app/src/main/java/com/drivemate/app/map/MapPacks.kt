package com.drivemate.app.map

import android.content.Context
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import java.io.RandomAccessFile
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import kotlin.coroutines.coroutineContext

/** Existing Drivemate-map PMTiles v3 release; no map server or API key needed after download. */
class MapPacks(private val context: Context) {
    data class Pack(val id: String, val name: String, val bytes: Long, val sha: String,
                    val west: Double, val south: Double, val east: Double, val north: Double) {
        fun covers(lat: Double, lon: Double) = lat in south..north && lon in west..east
    }
    data class State(val message: String = "Choose a region to use maps offline", val downloading: Boolean = false,
                     val installed: Set<String> = emptySet(), val revision: Int = 0)
    companion object {
        const val RELEASE = "tiles-20261215T1034Z"
        val packs = listOf(
            Pack("england", "England", 1361902055, "c031ebc19ce2725866c3a74c2b0a3d54c8278beca8612b147e3b97e5d8c232a7", -6.5,49.8,2.1,55.9),
            Pack("wales", "Wales", 148410989, "40beb460c79b317e6c53eddf01831f1ee0c3e7dcb08c5d1097f8baea344661ce", -5.7,51.3,-2.5,53.6),
            Pack("scotland", "Scotland", 316645099, "3290504e53fc9dc1258817b5a822ec3e60102d10e22b4a24a7f1c0dbdd0770d7", -8.7,54.5,-.5,61.0),
            Pack("northern-ireland", "Northern Ireland", 76473262, "e0906c9b8972e045670a471b1b1f3e3ceaff5b05f2fb0d5ddab9cf75735b678f", -8.3,53.9,-5.3,55.4),
            Pack("world-z0-6", "World overview", 45193337, "375198e5568b70ff781d1164049772640cb790d6e46d59941f3830a6f02c0e97", -180.0,-85.0,180.0,85.0),
        )
    }
    private val root = File(context.filesDir, "maps/$RELEASE").also { it.mkdirs() }
    private val _state = MutableStateFlow(State(installed = packs.filter(::installed).map { it.id }.toSet()))
    val state = _state.asStateFlow()
    fun file(p: Pack) = File(root, "${p.id}.pmtiles")
    private fun installed(p: Pack) = file(p).length() == p.bytes &&
        File(root, "${p.id}.checked").let { it.isFile && it.readText() == p.sha }
    fun files(): List<File> {
        val installed = packs.filter { it.id in _state.value.installed }.map(::file)
        // Test runner may supply a small real-data fixture through run-as into private app storage.
        // Release builds never load it, and it never marks a downloadable region as installed.
        val fixture = File(context.filesDir,"map-ci.pmtiles")
        return if(context.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE != 0 &&
                  fixture.isFile && fixture.length() in 127..1_000_000) installed+fixture else installed
    }
    // Bounding boxes overlap near country borders. Offer candidates rather than infer a country from a rectangle.
    fun nearby(lat: Double?, lon: Double?): List<Pack> = if (lat == null || lon == null) emptyList() else
        packs.filter { it.id != "world-z0-6" && it.covers(lat, lon) }
    private fun unmetered(): Boolean {
        val cm = context.getSystemService(ConnectivityManager::class.java)
        val caps = cm.getNetworkCapabilities(cm.activeNetwork) ?: return false
        return caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED) &&
            caps.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED)
    }
    /** One Activity-owned job invokes this at a time. Partial downloads resume, installs publish only after verification. */
    suspend fun download(pack: Pack) = withContext(Dispatchers.IO) {
        if (installed(pack)) return@withContext
        val part = File(root, "${pack.id}.partial")
        _state.value = _state.value.copy(downloading = true)
        try {
            if (!unmetered()) throw IOException("Connect to Wi-Fi to download maps")
            if (part.length() > pack.bytes) part.delete()
            var have = part.length()
            if (root.usableSpace < pack.bytes-have+16_000_000) throw IOException("Not enough space for ${pack.name}")
            if (have < pack.bytes) {
                val c = URL("https://github.com/phuk-prog/Drivemate-map/releases/download/$RELEASE/${pack.id}.pmtiles").openConnection() as HttpURLConnection
                c.connectTimeout = 30_000; c.readTimeout = 30_000
                c.setRequestProperty("Accept-Encoding", "identity")
                if (have > 0) c.setRequestProperty("Range", "bytes=$have-")
                try {
                    when (c.responseCode) {
                        200 -> have = 0
                        206 -> if (!c.getHeaderField("Content-Range").orEmpty().startsWith("bytes $have-")) throw IOException("Invalid resumed map download")
                        else -> throw IOException("Map download failed (${c.responseCode})")
                    }
                    RandomAccessFile(part, "rw").use { out ->
                        out.setLength(have); out.seek(have)
                        c.inputStream.use { input ->
                            val buf = ByteArray(128*1024)
                            var reported = -1L
                            while (true) {
                                coroutineContext.ensureActive()
                                if (!unmetered()) throw IOException("Download paused: connect to Wi-Fi to resume")
                                val n = input.read(buf); if (n < 0) break
                                if (n > pack.bytes-have) throw IOException("Map download is larger than expected")
                                out.write(buf,0,n); have += n
                                if (have/1_000_000 != reported) {
                                    reported = have/1_000_000
                                    _state.value = _state.value.copy(message = "${pack.name}: $reported / ${pack.bytes/1_000_000} MB")
                                }
                            }
                        }
                        out.fd.sync()
                    }
                } finally { c.disconnect() }
            }
            _state.value = _state.value.copy(message = "Checking ${pack.name}…")
            val md = MessageDigest.getInstance("SHA-256")
            part.inputStream().use { input ->
                val buf = ByteArray(1024*1024)
                while (true) { coroutineContext.ensureActive(); val n=input.read(buf); if(n<0) break; md.update(buf,0,n) }
            }
            val sha = md.digest().joinToString("") { "%02x".format(it) }
            if (part.length()!=pack.bytes || sha!=pack.sha) {part.delete(); throw IOException("Map file is damaged; download it again")}
            // Validate the actual archive as well as its release identity before exposing it.
            MapArchive(part).use { }
            if (!part.renameTo(file(pack))) throw IOException("Could not install map")
            File(root,"${pack.id}.checked").writeText(pack.sha)
            _state.value = _state.value.copy(message = "${pack.name} ready offline", installed = _state.value.installed+pack.id,
                                            revision = _state.value.revision+1)
        } catch (e: IOException) {
            _state.value = _state.value.copy(message = e.message ?: "Map download failed")
        } finally { _state.value = _state.value.copy(downloading = false) }
    }
}

/** Owned and read by a single map-loading worker, never the UI/render thread. */
class MapArchive(file: File) : AutoCloseable {
    private val stream = RandomAccessFile(file,"r")
    val reader: PmTilesReader = try {
        PmTilesReader.open(object : PmTilesReader.Source {
            override fun size() = stream.length()
            override fun read(offset: Long, length: Int): ByteArray = ByteArray(length).also {stream.seek(offset);stream.readFully(it)}
        })
    } catch (e: Exception) {stream.close();throw e}
    override fun close() = stream.close()
}
