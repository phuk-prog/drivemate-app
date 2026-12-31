package com.drivemate.app.voice

import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import kotlin.math.PI
import kotlin.math.sin

/** The short sounds that go before the words, and the one that has none, made here so that nothing has to be shipped. */
internal class Tones(private val dir: File) {
    private val made = HashMap<Sound, File?>()

    /** The sound as a file, or null for none (or when it could not be written: then there are only the words). */
    fun file(s: Sound): File? = if (s == Sound.None) null else made.getOrPut(s) {
        runCatching { File(dir, "sound-${s.name.lowercase()}.wav").apply { writeBytes(when (s) { Sound.Turn -> wav(TURN, 0.35); Sound.Fast -> wav(FAST, 0.45); else -> wav(DANGER, 0.6) }) } }.getOrNull()
    }

    companion object {
        /** All are this long, the short rest before the words included. */
        const val SECONDS = 0.35
        private const val RATE = 22_050
        private val TURN = listOf(587.0, 880.0)
        private val DANGER = listOf(740.0, 740.0)
        private val FAST = listOf(1175.0)

        /** Notes of 0.12 s with a gap of 0.03 s, each swelling and fading so that nothing clicks. */
        fun wav(notes: List<Double>, loud: Double): ByteArray {
            val n = (RATE * SECONDS).toInt()
            val out = ByteBuffer.allocate(44 + n * 2).order(ByteOrder.LITTLE_ENDIAN)
            out.put("RIFF".toByteArray()).putInt(36 + n * 2).put("WAVEfmt ".toByteArray()).putInt(16).putShort(1).putShort(1)
                .putInt(RATE).putInt(RATE * 2).putShort(2).putShort(16).put("data".toByteArray()).putInt(n * 2)
            for (i in 0 until n) {
                val t = i / RATE.toDouble()
                val k = (t / 0.15).toInt()
                val at = t - k * 0.15
                val v = if (k >= notes.size || at >= 0.12) 0.0 else sin(2 * PI * notes[k] * at) * minOf(1.0, at / 0.008, (0.12 - at) / 0.05)
                out.putShort((v * loud * Short.MAX_VALUE).toInt().toShort())
            }
            return out.array()
        }
    }
}
