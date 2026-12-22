package com.drivemate.app.ui

import android.app.Application

/** Stands in for DriveMateApp in screen tests: the real app starts the map engine, which needs GL. */
class ScreenTestApp : Application()
