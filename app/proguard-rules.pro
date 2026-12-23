# Native (JNI) methods must keep their names: the C++ side binds to them by name.
-keepclasseswithmembernames class * {
    native <methods>;
}

# Called from C++ by name while a map update is put together (jni_bridge.cpp).
-keep interface com.drivemate.app.engine.Engine$DeltaProgress { *; }
-keepclassmembers class * implements com.drivemate.app.engine.Engine$DeltaProgress { boolean at(double); }
