plugins {
    id("com.android.application")
}

val kit2dAndroidJava = rootProject.file("../../.deps/kit2d-android/java")
val kit2dProguard = rootProject.file("../../.deps/kit2d-android/kit2d-events.pro")

android {
    namespace = "com.retroblast.tv"
    compileSdk = 35

    defaultConfig {
        applicationId = "com.retroblast.tv"
        minSdk = 26
        targetSdk = 35
        versionCode = 1
        versionName = "0.1.0-phase0"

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
                    "-DRETROBLAST_BUILD_TESTS=OFF"
                )
            }
        }
    }

    sourceSets {
        getByName("main") {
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
