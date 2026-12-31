package com.drivemate.app.map

import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread
import org.junit.Assert.assertEquals
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test

class LabelSwapTest {
    @Test fun the_newest_whole_set_and_the_same_one_until_there_is_another() {
        val s = LabelSwap()
        assertEquals(0, s.latest().count)
        s.toFill().count = 1; s.filled()
        s.toFill().count = 2; s.filled()
        s.toFill().count = 3 // not done yet
        val l = s.latest()
        assertEquals(2, l.count)
        assertSame(l, s.latest())
        s.filled()
        assertEquals(3, s.latest().count)
    }

    /** One thread writes as fast as it can and the other reads: every set read is of one picture, and never an older one. */
    @Test fun never_half_of_one_and_half_of_another() {
        val s = LabelSwap()
        val done = AtomicBoolean()
        val writer = thread {
            for (k in 1..200_000) {
                val l = s.toFill()
                l.count = k
                l.data.fill(k.toFloat())
                s.filled()
            }
            done.set(true)
        }
        var last = 0
        var looks = 0
        while (!done.get()) {
            val l = s.latest()
            val k = l.count
            assertTrue("$k after $last", k >= last)
            for (f in l.data) assertEquals(k.toFloat(), f)
            assertEquals(k, l.count)
            last = k
            looks++
        }
        writer.join()
        assertEquals(200_000, s.latest().count)
        assertTrue(looks > 0)
    }
}
