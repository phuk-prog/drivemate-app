# Native (JNI) methods must keep their names: the C++ side binds to them by name.
-keepclasseswithmembernames class * {
    native <methods>;
}

# Android Auto reads the screens field by field, by name: the car library brings its own rules for them (@KeepFields), and the
# service is kept because the manifest names it. tools/ci/phone_check.sh opens the shrunk app and looks for the service.

# So that a crash log can be read; the mapping file is kept beside each build.
-keepattributes SourceFile,LineNumberTable

# Called from C++ by name while a map update is put together (jni_bridge.cpp).
-keep interface com.drivemate.app.engine.Engine$DeltaProgress { *; }
-keepclassmembers class * implements com.drivemate.app.engine.Engine$DeltaProgress { boolean at(double); }
