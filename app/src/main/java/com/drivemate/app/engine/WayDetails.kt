package com.drivemate.app.engine

import java.io.IOException

/** Road names, numbers, lanes and limits beside the routing core (uk.dmcore.ways). */
class WayDetails private constructor(private var handle: Long) : AutoCloseable {
    internal val nativeHandle: Long get() = handle

    override fun close() {
        if (handle != 0L) {
            Engine.closeWays(handle)
            handle = 0L
        }
    }

    companion object {
        @Throws(IOException::class)
        fun open(path: String): WayDetails = WayDetails(Engine.openWays(path))
    }
}
