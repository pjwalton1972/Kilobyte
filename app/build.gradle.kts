// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

// Which app: Kilobyte (every computer), or RetroBeeb (-Pproduct=retrobeeb):
// the BBC Micro family alone, in BBC colours, with its own name, icon,
// identifiers, folder and version.
val product = (project.findProperty("product") as String?) ?: "kilobyte"
val retrobeeb = product == "retrobeeb"
val retrobeebVersion = "0.4.55"
val retrobeebVersionCode = 62

android {
    namespace = "uk.kilobyteduo"
    compileSdk = 36

    defaultConfig {
        applicationId = "uk.kilobyteduo"
        minSdk = 30
        targetSdk = 36
        versionCode = 279
        versionName = "0.99.111"
        ndk {
            abiFilters += listOf("arm64-v8a", "armeabi-v7a", "x86_64")
        }
        if (retrobeeb) {
            versionCode = retrobeebVersionCode
            versionName = retrobeebVersion
            externalNativeBuild { cmake { arguments += "-DKB_RETROBEEB=ON" } }      // without the 486 and Pentium PCs
        }
        buildConfigField("String", "APP_NAME", if (retrobeeb) "\"RetroBeeb\"" else "\"Kilobyte\"")
        buildConfigField("String", "APP_FOLDER", if (retrobeeb) "\"RetroBeeb\"" else "\"KilobyteDuo\"")
        buildConfigField("String", "APP_SITE", if (retrobeeb) "\"github.com/pjwalton1972/RetroBeeb\"" else "\"github.com/pjwalton1972/Kilobyte\"")
        buildConfigField("String", "ONLY_MACHINES", if (retrobeeb) "\"bbc,electron,atom,acornsys\"" else "\"\"")
        buildConfigField("String", "FIRST_MACHINE", if (retrobeeb) "\"bbc\"" else "\"spectrum\"")
        buildConfigField("String", "FIRST_LOOK", if (retrobeeb) "\"BBC\"" else "\"DARK\"")
    }

    // Developer builds: one fixed key, when present, so every build installs
    // over the previous one (keeping save states).
    signingConfigs {
        if (!retrobeeb && rootProject.file("keystore/kilobyteduo.jks").exists()) create("shared") {
            storeFile = rootProject.file("keystore/kilobyteduo.jks")
            storePassword = "kilobyteduo"
            keyAlias = "kilobyteduo"
            keyPassword = "kilobyteduo"
        }
        if (retrobeeb && rootProject.file("keystore/retrobeeb-dev.jks").exists()) create("shared") {
            storeFile = rootProject.file("keystore/retrobeeb-dev.jks")
            storePassword = "retrobeeb"
            keyAlias = "retrobeeb"
            keyPassword = "retrobeeb"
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
            manifestPlaceholders["appLabel"] = if (retrobeeb) "RetroBeeb" else "Kilobyte"
            if (retrobeeb) applicationId = "uk.retrobeeb.dev"
        }
        create("public") {
            dimension = "edition"
            applicationIdSuffix = ".public"
            versionNameSuffix = "-public"
            manifestPlaceholders["appLabel"] = if (retrobeeb) "RetroBeeb (public)" else "Kilobyte (public)"
            if (retrobeeb) applicationId = "uk.retrobeeb"          // + .public
            signingConfig = signingConfigs.findByName("public") ?: signingConfigs.findByName("shared")
            // Left out of the released Android app: computers that are only of
            // interest with their original software (better suited to a
            // desktop version). Family names from Machines.kt.
            buildConfigField("String", "HIDDEN_MACHINES", "\"\"")
            buildConfigField("boolean", "PLAY", "false")
        }
        // The Google Play edition: the public edition's computers and ROMs,
        // its own package name, and no All files access (Google allows that
        // only for file managers and the like): games live in Kilobyte's own
        // media folder, with Import to copy them in (Storage.kt). Uploaded as
        // an App Bundle, signed with the public key as Play's upload key.
        create("play") {
            dimension = "edition"
            applicationId = if (retrobeeb) "uk.retrobeeb" else "uk.kilobyte"
            manifestPlaceholders["appLabel"] = if (retrobeeb) "RetroBeeb" else "Kilobyte"
            signingConfig = signingConfigs.findByName("public") ?: signingConfigs.findByName("shared")
            buildConfigField("String", "HIDDEN_MACHINES", "\"\"")
            buildConfigField("boolean", "PLAY", "true")
        }
    }

    // RetroBeeb's icon and colours over Kilobyte's (in every edition)
    if (retrobeeb) for (f in listOf("personal", "public", "play")) sourceSets.getByName(f).res.srcDir("src/retrobeeb/res")
    // RetroBeeb's discs: in every RetroBeeb, and in Kilobyte's own developer build (the BBC ROMs are in main, for every edition)
    if (retrobeeb) for (f in listOf("personal", "public", "play")) sourceSets.getByName(f).assets.srcDir("src/retrobeeb/assets")
    else sourceSets.getByName("personal").assets.srcDir("src/retrobeeb/assets")

    // (and not the Commodore 900's system disc; the first line is aapt's own default list)
    if (retrobeeb) androidResources {
        ignoreAssetsPattern = "!.svn:!.git:!.ds_store:!*.scc:.*:<dir>_*:!CVS:!thumbs.db:!picasa.ini:!*~" +
            ":!c900*:!cpm22-cpc*:!cpm22-pcw*:!cpm22-plus3*:!cpm22-altair*:!cpm22-kaypro*:!cpm22-osborne1*:!cpm22-sorcerer*:!opencoherent.txt"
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
