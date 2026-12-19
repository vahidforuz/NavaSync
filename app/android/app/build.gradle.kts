plugins {
    id("com.android.application")
    // The Flutter Gradle Plugin must be applied after the Android and Kotlin Gradle plugins.
    id("dev.flutter.flutter-gradle-plugin")
}

android {
    namespace = "com.example.navasync_app"
    compileSdk = flutter.compileSdkVersion
    ndkVersion = flutter.ndkVersion

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }

    defaultConfig {
        // TODO: Specify your own unique Application ID (https://developer.android.com/studio/build/application-id.html).
        applicationId = "com.example.navasync_app"
        // You can update the following values to match your application needs.
        // For more information, see: https://flutter.dev/to/review-gradle-config.
        minSdk = flutter.minSdkVersion
        targetSdk = flutter.targetSdkVersion
        // Uses the version code from pubspec.yaml. When using split APKs, 1000 * ABI_VERSION
        // is added automatically by Flutter. (https://developer.android.com/studio/build/configure-apk-splits#configure-APK-versions)
        // You can force using the value of versionCode by specifying the `-P force-version-code-ignoring-abi=true`
        // flag during build.
        versionCode = flutter.versionCode
        versionName = flutter.versionName
    }

    buildTypes {
        release {
            // TODO: Add your own signing config for the release build.
            // Signing with the debug keys for now, so `flutter run --release` works.
            signingConfig = signingConfigs.getByName("debug")
        }
    }
}

// --------------------------------------------------------------------------
// NavaSync native engine (libnavasync_c.so and its shared dependencies).
//
// tools/build_android_native.sh cross-compiles the C++ engine, OpenCV, Verovio
// and stages PDFium + the NDK C++ runtime under build/android/ in the
// repository; that directory is packaged as jniLibs, and Verovio's fonts as
// APK assets (extracted by MainActivity). The script is incremental.
//
// The ABIs follow Flutter's --target-platform (all three by default); they can
// be overridden with -Pnavasync.abis=arm64-v8a,x86_64.
val navasyncRoot: File = rootDir.resolve("../..").canonicalFile
val navasyncNativeOut: File = navasyncRoot.resolve("build/android")
val flutterToAndroidAbi =
    mapOf(
        "android-arm64" to "arm64-v8a",
        "android-arm" to "armeabi-v7a",
        "android-x64" to "x86_64",
    )
val navasyncAbis: List<String> =
    (project.findProperty("navasync.abis") as String?)
        ?.split(',')
        ?.map { it.trim() }
        ?.filter { it.isNotEmpty() }
        ?: (project.findProperty("target-platform") as String?)
            ?.split(',')
            ?.map { platform ->
                flutterToAndroidAbi[platform.trim()]
                    ?: throw GradleException(
                        "The NavaSync engine is not built for '$platform' " +
                            "(supported: ${flutterToAndroidAbi.keys.joinToString()})",
                    )
            }
        ?: flutterToAndroidAbi.values.toList()

val buildNavaSyncNative by tasks.registering(Exec::class) {
    group = "build"
    description = "Cross-compiles libnavasync_c.so and its dependencies for ${navasyncAbis.joinToString()}"
    workingDir = navasyncRoot
    // The same NDK as the rest of the Android build (android.ndkVersion).
    doFirst { environment("ANDROID_NDK_HOME", android.ndkDirectory.absolutePath) }
    commandLine(
        listOf("bash", "tools/build_android_native.sh") + navasyncAbis.flatMap { listOf("--abi", it) },
    )
    doLast {
        // The APK must never be produced without the engine for an advertised ABI.
        for (abi in navasyncAbis) {
            val engine = navasyncNativeOut.resolve("jniLibs/$abi/libnavasync_c.so")
            if (!engine.isFile) throw GradleException("Missing native engine: $engine")
        }
    }
}

android {
    sourceSets {
        getByName("main") {
            jniLibs.srcDir(navasyncNativeOut.resolve("jniLibs"))
            assets.srcDir(navasyncNativeOut.resolve("assets"))
        }
    }
    packaging {
        // Another plugin may also ship the NDK C++ runtime; the copies are identical.
        jniLibs.pickFirsts += "**/libc++_shared.so"
    }
}

tasks.named("preBuild") { dependsOn(buildNavaSyncNative) }

kotlin {
    compilerOptions {
        jvmTarget = org.jetbrains.kotlin.gradle.dsl.JvmTarget.JVM_17
    }
}

flutter {
    source = "../.."
}
