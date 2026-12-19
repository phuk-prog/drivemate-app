# Map features are constructed by name through JNI. Keep the constructor and
# descriptor stable when the release shrinker cannot see a Kotlin call to it.
-keep class com.drivemate.app.map.MapFeature { *; }
