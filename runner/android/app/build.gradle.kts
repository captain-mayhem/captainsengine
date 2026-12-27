import java.io.StringReader
import java.util.Properties
import javax.inject.Inject

plugins {
    id("com.android.application")
}

// the engine's checkout, whose CMakeLists.txt builds libCGERunner.so and the
// engine's libCGE.so
val cgeDir: File = rootDir.resolve("../..").canonicalFile

// The game, as the editor's export lays it out:
//   game.properties  applicationId, name, versionName, versionCode and
//                    orientation (a screenOrientation of the manifest); UTF-8
//   assets/          engine.ini and game.zip
//   res/             the icon, mipmap-xxxhdpi/ic_launcher.png, if it has one
val gameDir: File = file(providers.gradleProperty("cge.game").orNull
    ?: throw GradleException("cge.game is missing: this project is built by CGEditor --export <project> android <folder>"))
val game = Properties().apply {
    load(StringReader(providers.fileContents(layout.projectDirectory.file(gameDir.resolve("game.properties").path)).asText.get()))
}

// The release signing key comes from Gradle properties, e.g. in
// ~/.gradle/gradle.properties; without them the APK is signed with the
// machine's debug key, which is enough to install it.
val releaseKeystore = providers.gradleProperty("cge.keystore")

android {
    namespace = "de.captain.cge.runner"
    compileSdk = 37
    ndkVersion = "30.0.16248370"

    defaultConfig {
        applicationId = game.getProperty("applicationId")
        minSdk = 24
        targetSdk = 36
        versionCode = game.getProperty("versionCode").toInt()
        versionName = game.getProperty("versionName")
        manifestPlaceholders["gameName"] = game.getProperty("name")
        manifestPlaceholders["gameOrientation"] = game.getProperty("orientation")
        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }
        externalNativeBuild {
            cmake {
                // the engine and the runner share STL objects
                arguments += listOf("-DANDROID_STL=c++_shared",
                    "-DPROJECT_OSMRACER=OFF", "-DPROJECT_ADVENTURE=OFF")
                targets += "CGERunner"
            }
        }
    }

    externalNativeBuild {
        cmake {
            path = cgeDir.resolve("CMakeLists.txt")
            // the SDK's CMake, which comes with Ninja; Gradle installs it
            version = "4.1.2"
        }
    }

    sourceSets {
        getByName("main") {
            // de.captain.cge.CgeActivity
            java.srcDir(cgeDir.resolve("Engine/android/java"))
        }
    }

    androidResources {
        // game.zip is compressed already
        noCompress += "zip"
    }

    signingConfigs {
        if (releaseKeystore.isPresent) {
            create("release") {
                storeFile = file(releaseKeystore.get())
                storePassword = providers.gradleProperty("cge.keystorePassword").orNull
                keyAlias = providers.gradleProperty("cge.keyAlias").orNull
                keyPassword = providers.gradleProperty("cge.keyPassword").orNull
            }
        }
    }

    buildTypes {
        getByName("release") {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName(if (releaseKeystore.isPresent) "release" else "debug")
        }
    }

    lint {
        checkReleaseBuilds = false
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

// The runner's assets: the game's archive and engine.ini, and the engine's
// fonts (fonts/), as next to the desktop program.
abstract class CollectAssets : DefaultTask() {
    @get:InputDirectory
    abstract val game: DirectoryProperty

    @get:InputDirectory
    abstract val fonts: DirectoryProperty

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @get:Inject
    abstract val fs: FileSystemOperations

    @TaskAction
    fun collect() {
        fs.sync {
            into(outputDir)
            from(game)
            from(fonts) { into("fonts") }
        }
    }
}

// The game's icon, or the default one (default/) for a game without
abstract class CollectIcon : DefaultTask() {
    @get:InputDirectory
    abstract val icon: DirectoryProperty

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @get:Inject
    abstract val fs: FileSystemOperations

    @TaskAction
    fun collect() {
        fs.sync {
            into(outputDir)
            from(icon)
        }
    }
}

val collectAssets = tasks.register<CollectAssets>("collectAssets") {
    game = gameDir.resolve("assets")
    fonts = cgeDir.resolve("Engine/fonts")
}

val collectIcon = tasks.register<CollectIcon>("collectIcon") {
    icon = gameDir.resolve("res").takeIf { it.isDirectory } ?: projectDir.resolve("default")
}

androidComponents {
    onVariants { variant ->
        variant.sources.assets?.addGeneratedSourceDirectory(collectAssets, CollectAssets::outputDir)
        variant.sources.res?.addGeneratedSourceDirectory(collectIcon, CollectIcon::outputDir)
    }
}
