package com.drivemate.app.ui

import org.junit.Assert.assertEquals
import org.junit.Test

class OnTheRouteTest {
    @Test fun what_is_on_a_route_in_short() {
        assertEquals(null, onTheRoute(0, 0, 0))
        assertEquals("4 cameras · 2 bumps · 6 lights", onTheRoute(4, 2, 6))
        assertEquals("1 camera · 1 light", onTheRoute(1, 0, 1))
    }
}
