plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

// The same number as the system for the brick
val release = rootDir.resolve("../../VERSION").readText().trim()
val numbers = release.substringBefore('-').split('.').map { it.toInt() } + listOf(0, 0)

android {
    namespace = "dev.bricked.ev3"
    compileSdk { version = release(37) { minorApiLevel = 2 } }

    defaultConfig {
        applicationId = "dev.bricked.ev3"
        minSdk = 26
        targetSdk = 36
        versionCode = numbers[0] * 10000 + numbers[1] * 100 + numbers[2]
        versionName = release
    }

    // The key of the author is not in the project, see docs/13-android.md.
    val key = providers.environmentVariable("EV3_ANDROID_KEY").orNull
    if (key != null) {
        signingConfigs.create("author") {
            storeFile = file(key)
            storePassword = providers.environmentVariable("EV3_ANDROID_PASSWORD").orNull
            keyAlias = providers.environmentVariable("EV3_ANDROID_ALIAS").orNull ?: "ev3"
            keyPassword = storePassword
        }
    }

    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
            signingConfig = signingConfigs.findByName("author") ?: signingConfigs.getByName("debug")
        }
    }

    buildFeatures { compose = true }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    androidResources { localeFilters += listOf("en", "cs") }
    dependenciesInfo { includeInApk = false }
}

dependencies {
    implementation(platform("androidx.compose:compose-bom:2026.12.00"))
    implementation("androidx.compose.material3:material3")
    implementation("androidx.compose.material:material-icons-extended:1.7.8")
    implementation("androidx.activity:activity-compose:1.13.1")
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20250517")
}
