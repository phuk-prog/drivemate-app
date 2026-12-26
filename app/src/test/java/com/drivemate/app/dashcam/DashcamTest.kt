package com.drivemate.app.dashcam

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** What is overwritten, what never is, and what filming gives way to. */
class DashcamTest {
    @get:Rule val folder = TemporaryFolder()

    private fun DashcamFiles.add(fromMs: Long, bytes: Int, keep: Boolean = false) =
        fresh().let { f -> f.writeBytes(ByteArray(bytes)); finish(f, fromMs, keep)!!.also { it.file.setLastModified(fromMs + 30_000) } }

    @Test fun overwritesTheOldestAndNeverAKeptOne() {
        val files = DashcamFiles(folder.root)
        files.add(1_000_000, 1000, keep = true)
        for (i in 2..5) files.add(i * 1_000_000L, 1000)
        files.makeRoom(limit = 2 * DashcamFiles.PIECE + 3000, free = Long.MAX_VALUE / 2)
        assertEquals(listOf(5_000_000L, 4_000_000L), files.pieces(false).map { it.fromMs })
        assertEquals(listOf(1_000_000L), files.pieces(true).map { it.fromMs })
        files.makeRoom(limit = 0, free = 0)
        assertEquals(1, files.pieces(true).size)
    }

    @Test fun keepsTheLastPiecesOnly() {
        val files = DashcamFiles(folder.root)
        for (i in 1..4) files.add(i * 100_000L, 10)
        assertEquals(2, files.keepSince(330_000))
        assertEquals(listOf(400_000L, 300_000L), files.pieces(true).map { it.fromMs })
        assertEquals(2, files.pieces(false).size)
    }

    @Test fun givesWayToTheDrive() {
        val fine = Phone(allowed = true, heat = 0, battery = 80, charging = false, room = 50_000_000_000, kept = 0)
        val limit = 2_000_000_000L
        assertNull(whyNot(fine, limit))
        assertEquals(Why.NotAllowed, whyNot(fine.copy(allowed = false), limit))
        assertEquals(Why.Hot, whyNot(fine.copy(heat = 2), limit))
        assertEquals(Why.Hot, whyNot(fine.copy(heat = 1), limit, was = Why.Hot))
        assertEquals(Why.Battery, whyNot(fine.copy(battery = 15), limit))
        assertNull(whyNot(fine.copy(battery = 15, charging = true), limit))
        assertEquals(Why.Storage, whyNot(fine.copy(room = 900_000_000), limit))
        assertEquals(Why.Full, whyNot(fine.copy(kept = 1_900_000_000), limit))
    }
}
