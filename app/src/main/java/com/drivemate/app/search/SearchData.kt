package com.drivemate.app.search

import com.drivemate.app.BuildConfig

import android.content.Context
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.withContext
import java.io.File
import java.io.FileInputStream
import java.io.FileOutputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest
import java.util.zip.GZIPInputStream

/**
 * The UK search file (places, streets, postcodes), pinned to one release of
 * this repo's "Search data" workflow by SHA-256. Downloaded with the routing
 * data; works offline after that.
 */
class SearchData(context: Context, private val address: String = URL_GZ) {
    sealed interface State {
        data object NotInstalled : State
        data class Downloading(val done: Long, val total: Long) : State
        data object Checking : State
        data class Ready(val file: File) : State
        data class Failed(val message: String) : State
    }

    companion object {
        const val RELEASE = BuildConfig.SEARCH_RELEASE // from data-versions.json
        const val GZ_SHA256 = BuildConfig.SEARCH_GZ_SHA256
        const val GZ_BYTES = BuildConfig.SEARCH_GZ_BYTES
        /** Size of the unpacked index. */
        const val RAW_BYTES = BuildConfig.SEARCH_RAW_BYTES
        const val RAW_SHA256 = BuildConfig.SEARCH_RAW_SHA256
        private const val URL_GZ = "https://github.com/phuk-prog/drivemate-app/releases/download/$RELEASE/uk.dmsearch.gz"
    }

    private val folder = File(context.filesDir, "search/$RELEASE")
    val file = File(folder, "uk.dmsearch")
    private val marker = File(folder, "installed.txt")
    private val _state = MutableStateFlow<State>(if (installed()) State.Ready(file) else State.NotInstalled)
    val state: StateFlow<State> = _state.asStateFlow()

    fun installed() = file.exists() && marker.exists() && marker.readText().trim() == RAW_SHA256

    /** Bytes the search index takes on the phone. */
    fun sizeBytes(): Long = if (folder.exists()) folder.walkTopDown().filter { it.isFile }.sumOf { it.length() } else 0L

    /** Removes the search index. */
    fun delete() {
        folder.deleteRecursively()
        _state.value = State.NotInstalled
    }

    suspend fun download() = withContext(Dispatchers.IO) {
        if (installed()) {
            _state.value = State.Ready(file)
            return@withContext
        }
        try {
            folder.mkdirs()
            // Old releases go.
            folder.parentFile?.listFiles()?.filter { it.name != RELEASE }?.forEach { it.deleteRecursively() }
            // Room for the rest of the download, the unpacked index and a margin (bundle 7, item 29).
            val haveGz = File(folder, "uk.dmsearch.gz.partial").length().coerceIn(0L, GZ_BYTES)
            val needed = (GZ_BYTES - haveGz) + RAW_BYTES
            if (folder.usableSpace < needed + 50_000_000L) throw IOException("Not enough space: ${needed / 1_000_000} MB needed")
            val gz = File(folder, "uk.dmsearch.gz.partial")
            var have = if (gz.length() <= GZ_BYTES) gz.length() else 0L
            _state.value = State.Downloading(have, GZ_BYTES)
            if (have < GZ_BYTES) {
                val c = URL(address).openConnection() as HttpURLConnection
                c.connectTimeout = 30_000
                c.readTimeout = 60_000
                c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
                if (have > 0) c.setRequestProperty("Range", "bytes=$have-")
                try {
                    if (c.responseCode == 200) have = 0L else if (c.responseCode != 206) throw IOException("Download failed (${c.responseCode})")
                    FileOutputStream(gz, have > 0).use { out ->
                        c.inputStream.use { input ->
                            val buf = ByteArray(1 shl 16)
                            var since = 0L
                            while (true) {
                                kotlin.coroutines.coroutineContext.ensureActive()
                                val n = input.read(buf)
                                if (n < 0) break
                                out.write(buf, 0, n)
                                have += n
                                since += n
                                if (since > 500_000) {
                                    _state.value = State.Downloading(have, GZ_BYTES)
                                    since = 0
                                }
                            }
                        }
                    }
                } finally {
                    c.disconnect()
                }
            }
            _state.value = State.Checking
            if (sha256(gz) != GZ_SHA256) {
                gz.delete()
                throw IOException("Search data was damaged in the download; try again")
            }
            val raw = File(folder, "uk.dmsearch.partial")
            GZIPInputStream(FileInputStream(gz), 1 shl 16).use { i -> FileOutputStream(raw).use { i.copyTo(it, 1 shl 16) } }
            if (sha256(raw) != RAW_SHA256) {
                raw.delete()
                throw IOException("Search data is damaged")
            }
            raw.renameTo(file)
            gz.delete()
            marker.writeText(RAW_SHA256)
            _state.value = State.Ready(file)
        } catch (e: kotlinx.coroutines.CancellationException) {
            _state.value = State.NotInstalled
            throw e
        } catch (e: IOException) {
            _state.value = State.Failed(e.message ?: "Download failed")
        }
    }

    private fun sha256(f: File): String {
        val md = MessageDigest.getInstance("SHA-256")
        FileInputStream(f).use { input ->
            val buf = ByteArray(1 shl 20)
            while (true) {
                val n = input.read(buf)
                if (n < 0) break
                md.update(buf, 0, n)
            }
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }
}
