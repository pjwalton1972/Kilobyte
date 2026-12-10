// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "uk.kilobyteduo"
    compileSdk = 36

    defaultConfig {
        applicationId = "uk.kilobyteduo"
        minSdk = 30
        targetSdk = 36
        versionCode = 176
        versionName = "0.99.9"
        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }
    }

    // Developer builds: one fixed key, when present, so every build installs
    // over the previous one (keeping save states).
    signingConfigs {
        if (rootProject.file("keystore/kilobyteduo.jks").exists()) create("shared") {
            storeFile = rootProject.file("keystore/kilobyteduo.jks")
            storePassword = "kilobyteduo"
            keyAlias = "kilobyteduo"
            keyPassword = "kilobyteduo"
        }
        // The public edition's own key, given to the build by the public
        // repository's CI (secrets); absent here, so the shared key is used.
        System.getenv("KILOBYTE_KEYSTORE")?.takeIf { it.isNotEmpty() }?.let { path ->
            create("public") {
                storeFile = file(path)
                storePassword = System.getenv("KILOBYTE_KEYSTORE_PASSWORD")
                keyAlias = System.getenv("KILOBYTE_KEY_ALIAS") ?: "kilobyte"
                keyPassword = System.getenv("KILOBYTE_KEY_PASSWORD") ?: System.getenv("KILOBYTE_KEYSTORE_PASSWORD")
            }
        }
    }

    buildTypes {
        getByName("debug") {
            signingConfigs.findByName("shared")?.let { signingConfig = it }
        }
        getByName("release") {
            isMinifyEnabled = false
            // signed per edition (productFlavors)
        }
    }

    // Two editions. "public" is the released app: the free replacement ROMs and
    // the Sinclair/Amstrad ROMs that Amstrad lets emulators include.
    // "personal" is a developer build that can carry extra test files in
    // app/src/personal/assets.
    flavorDimensions += "edition"
    productFlavors {
        create("personal") {
            dimension = "edition"
            buildConfigField("String", "HIDDEN_MACHINES", "\"\"")
            buildConfigField("boolean", "PLAY", "false")
            signingConfig = signingConfigs.findByName("shared")
            manifestPlaceholders["appLabel"] = "Kilobyte"
        }
        create("public") {
            dimension = "edition"
            applicationIdSuffix = ".public"
            versionNameSuffix = "-public"
            manifestPlaceholders["appLabel"] = "Kilobyte (public)"
            signingConfig = signingConfigs.findByName("public") ?: signingConfigs.findByName("shared")
            // Left out of the released Android app: computers that are only of
            // interest with their original software (better suited to a
            // desktop version). Family names from Machines.kt.
            buildConfigField("String", "HIDDEN_MACHINES", "\"lisa,apricot,victor9k,rainbow,plexus,max80\"")
            buildConfigField("boolean", "PLAY", "false")
        }
        // The Google Play edition: the public edition's computers and ROMs,
        // its own package name, and no All files access (Google allows that
        // only for file managers and the like): games live in Kilobyte's own
        // media folder, with Import to copy them in (Storage.kt). Uploaded as
        // an App Bundle, signed with the public key as Play's upload key.
        create("play") {
            dimension = "edition"
            applicationId = "uk.kilobyte"
            manifestPlaceholders["appLabel"] = "Kilobyte"
            signingConfig = signingConfigs.findByName("public") ?: signingConfigs.findByName("shared")
            buildConfigField("String", "HIDDEN_MACHINES", "\"lisa,apricot,victor9k,rainbow,plexus,max80\"")
            buildConfigField("boolean", "PLAY", "true")
        }
    }

    buildFeatures {
        buildConfig = true
    }

    externalNativeBuild {
        cmake {
            path = file("src/main/cpp/CMakeLists.txt")
            version = "3.22.1"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
}

dependencies {
    // Foldables: where the fold is and whether it's half open (tabletop).
    implementation("androidx.window:window:1.3.0")
    implementation("androidx.window:window-java:1.3.0")
    implementation("androidx.core:core:1.13.1")
}
