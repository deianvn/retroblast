plugins {
    id("com.android.application")
}

val kit2dAndroidJava = rootProject.file("../../.deps/kit2d-android/java")
val kit2dProguard = rootProject.file("../../.deps/kit2d-android/kit2d-events.pro")

android {
    namespace = "com.retroblast.tv"
    compileSdk = 35
    ndkVersion = "28.2.13676358"

    defaultConfig {
        applicationId = "com.retroblast.tv"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.2.0"

        // ARM64 target first (NVIDIA Shield TV, Xiaomi TV Box / Google TV).
        ndk {
            abiFilters += listOf("arm64-v8a")
        }

        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    "-DRETROBLAST_USE_BUNDLED_SDL3=ON",
                    "-DRETROBLAST_BUILD_FCEUMM=ON",
                    "-DRETROBLAST_BUILD_TESTS=OFF",
                    "-DRETROBLAST_BUILD_ADDITIONAL_CORES=OFF"
                )
            }
        }
    }

    sourceSets {
        getByName("main") {
            assets.srcDir(rootProject.file("../../../kitfs/assets"))
            assets.srcDir(layout.buildDirectory.dir("generated/licenseAssets"))
            if (kit2dAndroidJava.exists()) {
                java.srcDir(kit2dAndroidJava)
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../../CMakeLists.txt")
            version = "3.24.0+"
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = false
            if (kit2dProguard.exists()) {
                proguardFiles(
                    getDefaultProguardFile("proguard-android-optimize.txt"),
                    kit2dProguard
                )
            }
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

// Preserve all third-party notices inside the distributed APK.
val prepareLicenseAssets by tasks.registering(Copy::class) {
    into(layout.buildDirectory.dir("generated/licenseAssets/licenses"))
    from(rootProject.file("../../licenses"))
    from(rootProject.file("../../LICENSE"))
    from(rootProject.file("../../NOTICE"))
    from(rootProject.file("../../docs/LICENSES.md"))
}
tasks.named("preBuild") { dependsOn(prepareLicenseAssets) }

val prepareEmulatorCores by tasks.registering(Exec::class) {
    workingDir(rootProject.file("../.."))
    inputs.file(rootProject.file("../../cmake/cores.json"))
    inputs.file(rootProject.file("../../scripts/build_cores.py"))
    inputs.file(rootProject.file("../../scripts/collect_core_notices.py"))
    outputs.dir(file("src/main/jniLibs/arm64-v8a"))
    doFirst {
        commandLine("python3", "scripts/build_cores.py", "--platform", "android",
            "--ndk", androidComponents.sdkComponents.sdkDirectory.get().asFile.resolve("ndk/${android.ndkVersion}").absolutePath,
            "--build-dir", "build/android-cores",
            "--output-dir", "targets/android-tv/app/src/main/jniLibs/arm64-v8a")
    }
}
tasks.named("preBuild") { dependsOn(prepareEmulatorCores) }
