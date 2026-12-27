package com.drivemate.app.map

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import java.nio.ByteBuffer
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext

/**
 * Satellite pictures for the map on the phone, one square at a time, for as long as they are wanted. [fetch]: a picture as a JPEG; it throws
 * when it cannot be had. Nothing is kept on the phone once the map lets go of it.
 */
class Pictures(private val map: MapEngine, private val fetch: (z: Int, x: Int, y: Int) -> ByteArray) {
    suspend fun run() {
        map.setPictures(true)
        val refused = HashMap<Triple<Int, Int, Int>, Long>()
        var pauseMs = LOOK_MS
        try {
            while (true) {
                delay(pauseMs)
                val now = System.currentTimeMillis()
                val want = map.wantedPictures().toList().chunked(3).map { Triple(it[0], it[1], it[2]) }.filter { (refused[it] ?: 0L) < now }.take(AT_ONCE)
                if (want.isEmpty()) { pauseMs = LOOK_MS; continue }
                val got = coroutineScope { want.map { t -> async(Dispatchers.IO) { t to one(t) } }.awaitAll() }
                for ((t, ok) in got) if (!ok) refused[t] = now + AGAIN_MS
                if (refused.size > 500) refused.clear()
                // No signal, or the key has had enough: not hammered.
                pauseMs = if (got.none { it.second }) minOf(pauseMs * 2, 30_000L) else 50L
            }
        } finally {
            map.setPictures(false)
        }
    }

    private suspend fun one(t: Triple<Int, Int, Int>): Boolean = withContext(Dispatchers.IO) {
        runCatching {
            val jpeg = fetch(t.first, t.second, t.third)
            val b = BitmapFactory.decodeByteArray(jpeg, 0, jpeg.size, BitmapFactory.Options().apply { inPreferredConfig = Bitmap.Config.ARGB_8888 }) ?: return@runCatching false
            val bytes = ByteBuffer.allocate(b.width * b.height * 4)
            b.copyPixelsToBuffer(bytes)
            map.addPicture(t.first, t.second, t.third, b.width, b.height, bytes.array())
            b.recycle()
            true
        }.getOrDefault(false)
    }

    private companion object {
        const val LOOK_MS = 400L
        const val AT_ONCE = 4
        const val AGAIN_MS = 60_000L
    }
}
