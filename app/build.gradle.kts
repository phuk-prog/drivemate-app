import java.net.URI
import java.security.MessageDigest

plugins {
    alias(libs.plugins.android.application)
    alias(libs.plugins.kotlin.compose)
}

/**
 * The UK overview map (zoom 0-10) built into the app, from Drivemate-map's
 * releases. Pinned by SHA-256; downloaded once into Gradle's cache, not kept in git.
 */
abstract class FetchMapBase : DefaultTask() {
    @get:Input abstract val url: Property<String>
    @get:Input abstract val sha256: Property<String>
    @get:Internal abstract val cacheDir: DirectoryProperty
    @get:OutputDirectory abstract val outputDir: DirectoryProperty

    @TaskAction
    fun fetch() {
        val cached = cacheDir.get().file("uk-base-${sha256.get()}.pmtiles").asFile
        if (!cached.exists() || hash(cached) != sha256.get()) {
            cached.parentFile.mkdirs()
            val part = File(cached.path + ".part")
            URI(url.get()).toURL().openStream().use { input -> part.outputStream().use { input.copyTo(it, 1 shl 20) } }
            check(hash(part) == sha256.get()) { "UK overview map download does not match its SHA-256" }
            part.renameTo(cached)
        }
        val out = outputDir.get().file("maps/uk-base.pmtiles").asFile
        out.parentFile.mkdirs()
        cached.copyTo(out, overwrite = true)
    }

    private fun hash(f: File): String {
        val md = MessageDigest.getInstance("SHA-256")
        f.inputStream().use { i ->
            val buf = ByteArray(1 shl 20)
            while (true) {
                val n = i.read(buf)
                if (n < 0) break
                md.update(buf, 0, n)
            }
        }
        return md.digest().joinToString("") { "%02x".format(it) }
    }
}

val fetchMapBase = tasks.register<FetchMapBase>("fetchMapBase") {
    url.set("https://github.com/phuk-prog/Drivemate-map/releases/download/map-packs-20261204/uk-base.pmtiles")
    sha256.set("5496b5ba839c744eab2cb32fef7561516635c80074726e6961f48f129019fc1a")
    cacheDir.set(File(gradle.gradleUserHomeDir, "drivemate-cache"))
}

androidComponents {
    onVariants { variant ->
        variant.sources.assets?.addGeneratedSourceDirectory(fetchMapBase, FetchMapBase::outputDir)
    }
}

android {
    namespace = "com.drivemate.app"
    compileSdk {
        version = release(37) { minorApiLevel = 2 }
    }
    ndkVersion = "30.0.16248370"

    defaultConfig {
        // New id, so the rebuild installs next to the old DriveMate
        // (com.drivemate.android) and the two can be compared on one phone.
        applicationId = "com.drivemate.app"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        minSdk = 34 // Android 14
        targetSdk = 36
        // CI passes -PdmVersionCode=<run number> so each test APK is identifiable; local builds keep 1.
        versionCode = (findProperty("dmVersionCode") as String?)?.toInt() ?: 1
        versionName = "0.1.0"
        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }
    }

    signingConfigs {
        // Test builds only. A fixed, non-secret debug key, so every test APK has
        // the same signature and installs over the last one. Release signing
        // stays off GitHub.
        getByName("debug") {
            storeFile = rootProject.file("app/debug.keystore")
            storePassword = "android"
            keyAlias = "androiddebugkey"
            keyPassword = "android"
        }
    }

    buildTypes {
        debug {
            signingConfig = signingConfigs.getByName("debug")
        }
        release {
            isMinifyEnabled = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    buildFeatures {
        compose = true
    }

    androidResources {
        // Map files are read in place (memory-mapped), so they must not be compressed in the APK.
        noCompress += "pmtiles"
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "4.1.2"
        }
    }
}

dependencies {
    androidTestImplementation("androidx.test:runner:1.6.2")
    androidTestImplementation("junit:junit:4.13.2")
    implementation(libs.androidx.core.ktx)
    implementation(libs.androidx.activity.compose)
    implementation(libs.androidx.lifecycle.runtime.ktx)
    implementation(libs.androidx.lifecycle.runtime.compose)
    implementation(libs.androidx.car.app)
    implementation(platform(libs.compose.bom))
    implementation(libs.compose.ui)
    implementation(libs.compose.foundation)
    implementation(libs.compose.material3)
    implementation(libs.compose.ui.tooling.preview)
    debugImplementation(libs.compose.ui.tooling)
    // JVM screen tests (Robolectric): no emulator needed. The engine's JNI library is built for the host
    // by tools/ci/build_host_jni.sh and found through DM_HOST_JNI_DIR.
    testImplementation(libs.junit)
    testImplementation(libs.robolectric)
    testImplementation(libs.androidx.test.core)
    testImplementation(platform(libs.compose.bom))
    testImplementation(libs.compose.ui.test.junit4)
    debugImplementation(libs.compose.ui.test.manifest)
}

android.testOptions.unitTests.isIncludeAndroidResources = true

// Robolectric's Android runtime, fetched by Gradle (which works on CI) and handed to
// Robolectric as a local folder, instead of Robolectric downloading it itself at test time.
val robolectricRuntime by configurations.creating
dependencies {
    robolectricRuntime("org.robolectric:android-all-instrumented:14-robolectric-10818077-i7")
}
val robolectricRuntimeDir = layout.buildDirectory.dir("robolectric-runtime")
val copyRobolectricRuntime by tasks.registering(Copy::class) {
    from(robolectricRuntime)
    into(robolectricRuntimeDir)
}

tasks.withType<Test>().configureEach {
    dependsOn(copyRobolectricRuntime)
    systemProperty("java.library.path", System.getenv("DM_HOST_JNI_DIR") ?: "")
    systemProperty("robolectric.dependency.dir", robolectricRuntimeDir.get().asFile.absolutePath)
    systemProperty("robolectric.offline", "true")
}
