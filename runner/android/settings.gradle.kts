// The Android project of CGERunner: an APK of a game made in the editor. The
// editor's export (Engine/export/exporter.cpp) runs it with
// -Pcge.game=<folder>, the folder that it filled for the game; see
// app/build.gradle.kts.

pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}

dependencyResolutionManagement {
    repositoriesMode = RepositoriesMode.FAIL_ON_PROJECT_REPOS
    repositories {
        google()
        mavenCentral()
    }
}

rootProject.name = "CGERunner"
include(":app")
