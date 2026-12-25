plugins {
    id("com.android.application")
}

dependencies {
    testImplementation("junit:junit:4.13.2")
}

val kit2dAndroidJava = rootProject.file("../../.deps/kit2d-android/java")
val kit2dProguard = rootProject.file("../../.deps/kit2d-android/kit2d-events.pro")
val androidAbis = listOf("arm64-v8a", "armeabi-v7a")
val emulatorCoreJniLibs = layout.buildDirectory.dir("generated/emulatorCores")
val genesisPrototype = providers.gradleProperty("genesisPrototype").map { it.toBooleanStrict() }.getOrElse(false)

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
        manifestPlaceholders["retroblastLabel"] =
            if (genesisPrototype) "@string/app_name_private" else "@string/app_name"

        ndk {
            abiFilters += androidAbis
        }

        externalNativeBuild {
            cmake {
                arguments += listOf(
                    "-DANDROID_STL=c++_shared",
                    "-DRETROBLAST_BUILD_FCEUMM=ON",
                    "-DRETROBLAST_BUILD_TESTS=OFF",
                    "-DRETROBLAST_BUILD_ADDITIONAL_CORES=OFF",
                    "-DRETROBLAST_ANDROID_GENESIS_PROTOTYPE=${if (genesisPrototype) "ON" else "OFF"}"
                )
            }
        }
    }

    androidComponents.beforeVariants(androidComponents.selector().withBuildType("release")) {
        if (genesisPrototype) it.enable = false
    }
    if (genesisPrototype) {
        logger.warn("LOCAL-ONLY GENESIS PROTOTYPE: release variants disabled; distribution licensing is not cleared.")
    }

    sourceSets {
        getByName("main") {
            assets.srcDir(rootProject.file("../../../kitfs/assets"))
            assets.srcDir(layout.buildDirectory.dir("generated/licenseAssets"))
            java.srcDir(kit2dAndroidJava)
            jniLibs.setSrcDirs(listOf(emulatorCoreJniLibs))
        }
    }

    externalNativeBuild {
        cmake {
            path = file("../../../CMakeLists.txt")
            version = "3.24.0+"
        }
    }

    buildTypes {
        debug {
            externalNativeBuild {
                cmake {
                    arguments += listOf(
                        "-DCMAKE_C_FLAGS_DEBUG=-O2 -g",
                        "-DCMAKE_CXX_FLAGS_DEBUG=-O2 -g"
                    )
                }
            }
        }
        release {
            isMinifyEnabled = false
            proguardFiles("proguard-rules.pro")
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
val prepareLicenseAssets by tasks.registering(Sync::class) {
    into(layout.buildDirectory.dir("generated/licenseAssets/licenses"))
    from(rootProject.file("../../licenses")) {
        exclude("swanstation/**", "bsnes2014/**", "blastem/**", "mednafen_bsnes/**", "parallel-n64/**")
    }
    from(rootProject.file("../../LICENSE"))
    from(rootProject.file("../../NOTICE"))
    from(rootProject.file("../../docs/LICENSES.md"))
    from(rootProject.file("../../docs/GPLV2-MIGRATION.md"))
}
tasks.named("preBuild") { dependsOn(prepareLicenseAssets) }

val prepareEmulatorCoreAbis = androidAbis.map { abi ->
    tasks.register<Exec>("prepareEmulatorCores" + abi.replace("-", "").replaceFirstChar { it.uppercase() }) {
        workingDir(rootProject.file("../.."))
        inputs.file(rootProject.file("../../cmake/cores.json"))
        inputs.property("genesisPrototype", genesisPrototype)
        inputs.dir(rootProject.file("../../cores/ares-md"))
        inputs.file(rootProject.file("../../scripts/build_cores.py"))
        inputs.file(rootProject.file("../../scripts/build_mupen_next.py"))
        inputs.file(rootProject.file("../../scripts/collect_core_notices.py"))
        // Refresh staged notices even when no core needs recompilation.
        inputs.file(rootProject.file("../../LICENSE"))
        inputs.file(rootProject.file("../../NOTICE"))
        inputs.file(rootProject.file("../../docs/LICENSES.md"))
        inputs.file(rootProject.file("../../docs/GPLV2-MIGRATION.md"))
        inputs.dir(rootProject.file("../../licenses"))
        outputs.dir(emulatorCoreJniLibs.map { it.dir(abi) })
        doFirst {
            val command = mutableListOf("python3", "scripts/build_cores.py", "--platform", "android",
                "--abi", abi,
                "--ndk", androidComponents.sdkComponents.sdkDirectory.get().asFile.resolve("ndk/${android.ndkVersion}").absolutePath,
                "--build-dir", if (abi == "arm64-v8a") "build/android-cores" else "build/android-cores/$abi",
                "--output-dir", emulatorCoreJniLibs.get().dir(abi).asFile.absolutePath)
            if (genesisPrototype) command += "--include-private-prototype-cores"
            commandLine(command)
        }
    }
}
val prepareEmulatorCores by tasks.registering {
    dependsOn(prepareEmulatorCoreAbis)
}
tasks.named("preBuild") { dependsOn(prepareEmulatorCores) }
val verifyCorePackaging by tasks.registering {
    dependsOn(prepareEmulatorCores)
    doLast {
        if (!genesisPrototype) {
            val forbidden = fileTree(emulatorCoreJniLibs).matching {
                include("**/*clownmdemu*.so")
            }.files
            check(forbidden.isEmpty()) {
                "Uncleared prototype core remains in ordinary build inputs: $forbidden"
            }
        }
    }
}
tasks.named("preBuild") { dependsOn(verifyCorePackaging) }
prepareLicenseAssets.configure {
    dependsOn(prepareEmulatorCores)
    from(emulatorCoreJniLibs.map { it.dir("arm64-v8a/licenses") }) {
        include("clownmdemu/**")
    }
}
