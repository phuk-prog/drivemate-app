# Native (JNI) methods must keep their names: the C++ side binds to them by name.
-keepclasseswithmembernames class * {
    native <methods>;
}
