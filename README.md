# Captain's Game Engine [![build](https://github.com/captain-mayhem/captainsengine/actions/workflows/build.yml/badge.svg)](https://github.com/captain-mayhem/captainsengine/actions/workflows/build.yml)
A cross-platform game engine with focus on classical point-and-click adventures

## The structure of the repository
On top level is the code of the engine and its main projects. In this Readme, they are sorted by importance:
* **Engine**: The core engine, renderer, system, io, physics, etc. Everything that is not adventure or project specific
* **Adventure**: The adventure engine, based on the core engine.
  * AdvEngine/Engine: The adventure engine written in C++.
  * Designer: the mighty adventure editor, the StoryDesigner (C++ on the engine's ImGui; Windows and Linux)
* editor: A very basic 3D scene editor for the core engine; it also loads and shows glTF and FBX models (`.gltf`, `.glb`, `.fbx`), with a panel for their nodes, animations and materials; it starts the level or the game with CGERunner
* runner: CGERunner, the program that runs a game made in the editor (Windows, Linux, the web, Android)
* OSMRacer: A car racing game based on OpenStreetMap data
* torchdelve: Torchdelve, a turn-based multiplayer dungeon crawler in 3D (client, server and the level compiler; Windows and Linux). `torchdelve/README.txt` is its manual; after installing, `python torchdelve/tools/install_pack.py build/install/<preset>` compiles its quests into the install folder. The build also lays the game out as installed, with the quests compiled, in `torchdelve/run/` of the build folder (`run/<config>/` with Visual Studio, whose debugger starts the programs there), so TDClient runs from the build without installing; `TORCHDELVE_CONTENT_PACK=<folder>` lays a content pack over it (as `install_pack.py --pack` does over an install)
* extern: The 3rd-party libraries used by the engine or its projects (libjpeg, Lua, etc.), as sources integrated into the CMake build

## How to build
Requirements: CMake 3.21 or newer and a C++20 compiler (Visual Studio 2022/2026, GCC 13). The Adventure also needs a Java JDK (found through `JAVA_HOME` or `PATH`).

`CMakePresets.json` has one configure preset per platform; each builds into `build/<preset>`:

| Preset | Platform | Needs |
|---|---|---|
| `default`, `debug` | Ninja, Release or Debug: Linux, or Windows from a developer prompt | Ninja |
| `windows` | Visual Studio 2026 solution, x64 | |
| `emscripten` | Web, single-threaded | `EMSDK` pointing to an emsdk (run `emsdk_env` first) |
| `emscripten-threads` | Web with pthreads and ASYNCIFY (`CGE_WEB_THREADS`) | the same |
| `android`, `android-x86_64` | Android (API 24) with the NDK's toolchain | `ANDROID_NDK_HOME` pointing to an NDK |

```
cmake --preset default
cmake --build --preset default
```

Paths that only exist on your machine (a JDK, an NDK) go into a `CMakeUserPresets.json` (not committed) with presets that inherit the ones above and set `environment` or `cacheVariables`.

### Unit tests
The engine's unit tests in `tests/` use googletest (`extern/googletest`) and need no window, so they also run on CI machines. They're built by default for desktop builds of the engine itself (`CGE_BUILD_TESTS`; off for Android, the web and when another project includes the engine). Run them with the test preset of the same name:

```
ctest --preset default      # or: ctest --preset windows
```

The test files are in `tests/data`; `tests/data/make_fixtures.py` writes them again. Each test run uses its own user folders (`UserDirs`) and removes them at the end.

### The web
The web build is WebAssembly with WebGL 2. Each application becomes a page: `<name>.html` (the engine's shell page, `Engine/web/shell.html`: the canvas over the whole browser window and a loading bar), `<name>.js`, `<name>.wasm` and `<name>.data` with its preloaded files. The engine is linked statically into it. Pages must be served over HTTP; for a quick test, `python -m http.server` in the folder with the files will do.

* **Two configurations:** single-threaded by default, which works on any web server. `CGE_WEB_THREADS=ON` (preset `emscripten-threads`) builds with pthreads and ASYNCIFY, for applications that wait for input in their own nested loop (`Engine::pumpFrame()` yields to the browser); its page must be served cross-origin isolated (the headers `Cross-Origin-Opener-Policy: same-origin` and `Cross-Origin-Embedder-Policy: require-corp`). Both run the engine's main loop on the browser's main thread, which must not block: there is no frame limiter (the browser paces the frames), and a single-threaded application can't wait in a nested loop.
* **Files:** the application's preloaded files are its assets (`Assets`); the user folders (`UserDirs`) are in IndexedDB, and the settings store is saved after each frame that changed it, since a page can be closed at any time.
* **Data packages:** files that several pages share or that are chosen when the page is opened, like the Adventure's games, go into a data package (`cge_web_package`). The page loads the packages named in its address before the application starts: `Adventure.html?data=demo` loads `demo.js` and `demo.data`.
* **Audio:** Web Audio; browsers start it only after the first click or tap on the page.
* **Input:** mouse, keyboard and touch (one finger acts as the left mouse button). The page keeps the browser's function of Ctrl+C/V/X, F5, F11 and F12. The clipboard holds the text copied last in the page; Ctrl+V brings the system clipboard's text with it.
* The Adventure runs in the browser: `Adventure.html?data=demo` with the demo game, whose package is installed next to it.

### Android
The `android` presets build the engine (and the Adventure's native library) with the NDK. An app is a Gradle project that runs CMake: the application is a shared library (`cge_add_application`) that the engine's activity `de.captain.cge.CgeActivity` (`Engine/android/java`) loads. The String array extra `de.captain.cge.ARGUMENTS` of the intent that starts it becomes the application's `argv[1]` and on.

The Adventure's Gradle project is `Adventure/android` (Android Studio's JDK or another JDK 17+ in `JAVA_HOME`, the SDK in `local.properties` or `ANDROID_HOME`). It has two flavors:

* **player** (`de.captain_online.adventure`): a list of games. A game is added from a folder or a `.zip` with its `game.dat` (also in a subfolder), picked with the system's file picker, and copied into the app's storage. A long press deletes a game; its saved games stay.
* **game**: one game packed into the APK, by default the demo. `-Padventure.game=<folder with game.dat>`, `-Padventure.applicationId=...`, `-Padventure.name=...` and `-Padventure.versionCode=...` (or the same in `gradle.properties`) make an app of another game. It copies the game into its storage at the first start after an installation or update.

```
cd Adventure/android
./gradlew assembleDebug        # app/build/outputs/apk/{player,game}/debug/
./gradlew bundleGameRelease -Padventure.game=C:/MyGame/data -Padventure.applicationId=com.example.mygame -Padventure.name="My Game"
```

The release signing key comes from the Gradle properties `adventure.keystore`, `adventure.keystorePassword`, `adventure.keyAlias` and `adventure.keyPassword`. In the game, a tap clicks where the finger is lifted (the hover text follows the finger while it moves), a long press does what the right button does, and back opens the game's menu. When the app goes into the background the game is saved, if it is not in a cutscene, and the next start continues there if the system ended the process; quitting the game from its menu starts it anew.

Notes:
* The engine is built as a shared library: `CGE.dll` on Windows, `libCGE.so` on Linux. Lua and Dear ImGui are part of it and exported, because applications use their APIs directly (and there must be one ImGui context). The other third-party libraries (zlib with minizip, libpng, libjpeg, giflib, FreeType, miniaudio, libogg and libvorbis, glad, cgltf) are linked into it statically and not exported. The OpenGL backend plugin has its own copy of glad.
* Audio (`Engine/audio`, `Engine::getAudio()`) is miniaudio, with libvorbis for Ogg Vorbis: one-shot sounds, music, players, PCM streams for applications that decode themselves, and effect buses (reverb, echo, chorus/flanger, distortion). zlib, libpng, libjpeg, FreeType, Dear ImGui, miniaudio, libogg and libvorbis are the same copies as in guitads. googletest is only used by the unit tests.
* The UI is Dear ImGui: the engine draws ImGui on top of every frame, so applications call ImGui's functions (`#include <imgui.h>`) in their `render()`. While ImGui wants the keyboard or the mouse (a text field is active, the mouse is over an ImGui window), the application doesn't get the keys and characters, and `Input::Mouse::isGuiClick()` is true. The console (`consol`, toggled with `~`) is an ImGui window.
* The physics module (ODE) is a separate library, `CGE::Physics`. It is built when `CGE_WITH_PHYSICS` is on, which is the default when OSMRacer is built.
* In the Adventure, Ctrl+R restarts the render device (as after a lost context on Android): the game is saved, rebuilt and loaded again.
* 3D models (`Engine/mesh`): `CGE::ModelFile` loads glTF 2.0 (`.gltf` with external or embedded data, `.glb`; parsed by cgltf) into meshes, materials and a hierarchy of named `SceneNode`s, binary FBX 7.x (`.fbx`, read by the engine itself: meshes, Lambert and Phong materials, the nodes with their pivots, the axes and unit converted) the same way, and OBJ and OFF as one node. `ModelFile`'s header lists what is read and what is left out. `ModelFile::save` writes a model as glTF (`.gltf` with its `.bin` and image files, or one `.glb`; with cgltf's writer): the nodes, the meshes and the materials with their textures; skins and animations aren't written yet. `ModelFile::create` makes an empty model to fill in code (`addMesh`, `addMaterial`), `load` also reads glTF, GLB and FBX from bytes in memory, and `SaveOptions::referenceImageFiles` lets a `.gltf` name PNG and JPEG files where they are instead of copying them; `MaterialTexture::fromFile` is a texture of an image file that is read only when it is first drawn. Model files and levels that name the same image file share one texture (`MaterialTexture::findShared`), so its image is decoded once. engine.ini's `maxMaterialTextureSize` limits the textures of models and levels: a larger image is halved when it is loaded until it fits (`Gfx::setMaterialTextureLimit`). engine.ini knows the platform (`platform` is "windows", "linux", "web" or "android"), so the web can load smaller textures from the same files: `if platform == "web" then maxMaterialTextureSize = 1024 end`. `Image::savePng` writes PNG files. glTF's metallic-roughness materials are drawn with the engine's physically based shader (`BuiltinShader::Pbr`, and `PbrVertexColor` for meshes with vertex colours; `Engine/shaders/pbr.glsl`): glTF's BRDF with the base colour, metalness, roughness, emissive colour and the metallic-roughness, normal, occlusion and emissive textures, lit by the engine's lights. Other materials keep the Phong shader (`BuiltinShader::Lit`); the light prepass draws both with Phong. A scene can have any number of lights: each model's draw takes the 8 that reach its bounds most (`CGE::chooseLights`, `renderer/light.h`), and a point or spot light can have a radius, where its falloff is windowed to zero as in Unreal. Animations (`Engine/mesh/animation.h`): glTF's animations become `CGE::AnimationClip`s (translations, rotations and scales of nodes, with step, linear and cubic-spline keys), and a game can make clips in code; a `CGE::AnimationPlayer` plays them on a node hierarchy (a model file's nodes or a copy of them): looped or once, at a speed, with events at the end and cross-fades between clips. Time goes on only by `update(dt)`, so a run is the same every time. Skinned meshes (`Engine/mesh/skin.h`): glTF's skins become `CGE::Skin`s of their `Model`s, whose joints are nodes, so the animations move them; each vertex follows its strongest four joints, skinned on the GPU (the skinned variants of the lit shaders, `BuiltinShader::LitSkinned` to `PbrVertexColorSkinned`, with `Engine/shaders/skinning.glsl`), up to 64 joints a skin.
* Importing from other engines (`Engine/import`): `CGE::Unreal::Package` reads Unreal Engine 4 packages (`.uasset`, `.umap`; uncooked and versioned, as a project keeps them, file versions of 4.0 to 4.27): the names, imports and exports, the exports' tagged properties (numbers, names, strings, texts, enums, object and soft object references, structs, arrays, sets and maps) and their bulk data (inline or at the end of the file, plain or in zlib-compressed blocks). `CGE::Unreal::ProjectFiles` lists a project's files in a folder or a zip. `CGEditor --dump <package> [<output.json>]` writes a package as JSON, `CGEditor --dump <project folder or zip> <output folder>` all of a project's packages. `CGE::Unreal::importProject` (`Engine/import/unreal/importer.h`) imports a project's static meshes with their materials and textures as glTF models and PNG files: the geometry from the FBX file a mesh was imported from, if it is there unchanged (its MD5), else from the package's own source geometry (the mesh description), in metres and the engine's axes, one primitive per material slot; the material instances as metallic-roughness materials, their textures' roles guessed from the textures' settings and the parameters' names, or given by a mapping file (JSON) per master material or material; the textures from their source images, 8 bits per channel, normal maps turned to OpenGL's convention, with an optional size cap; and the levels (`.umap`) as CGE levels: static mesh actors and foliage instances as model copies with their material overrides, point, spot, rect (as spot), directional and sky lights (the point and spot lights with Unreal's attenuation radius), cameras (the first one the start camera) and the outliner's folders as nodes, Unreal's basic shapes made as models. What is approximated or left out is listed in a report. The importers share one interface, `CGE::Importer` (`Engine/import/importer.h`: `canImport`, `scan`, `run` with options, progress and cancelling, and a report), found by the source with `CGE::findImporter`. In the editor, File, Import... opens the import window: the project (a folder, a `.uproject` or a zip), what it holds (models, materials, textures, levels), the models and levels to import (a level brings the models it places), the target folder below the working directory, the texture cap and the mapping file; the import runs in the background with its progress and a Cancel button, and the report lists what was written, with the levels to open. `CGEditor --scan <project>` lists what a project holds, `CGEditor --import <project> <output folder> [--mapping <file.json>] [--max-texture <size>] [--mesh-descriptions] [--asset-folder <path>] [--light-scale <x>] [--only <asset>]...` imports it from a script; the same project gives the same files. The engine isn't affiliated with Epic Games; whether an asset may be used outside its engine is up to its licence.
* Games made in the editor (`Engine/game`): a game is a folder with its assets and its project file, `project.json` (`CGE::ProjectSettings`: the name, the main level, the window, the input actions with their keys, mouse buttons and gamepad buttons, the rate of the physics steps). `CGE::Game` opens such a folder, or a zip of it, starts a level and draws it through its start camera, with a fixed physics step. It runs the Lua scripts of the level and its nodes (`CGE::GameScripts`; a script is a `.lua` file among the assets, with functions as `ready`, `process` and `input` and an API named after Godot's: [Engine/game/scripting.md](Engine/game/scripting.md)) and gives them the project's input actions from the keyboard and the mouse. Gamepads, physics and the window's stretching aren't there yet: the project file only stores their settings. `CGERunner [<project>] [--level <level.json>] [--verbose]` runs a game in a window; without a project it takes the one in its working directory, or `game.zip` there (on the web a data package: `CGERunner.html?data=<name>`). `CGERunner <project> --write-frames <folder> --frames <n> --fixed-fps <n> --size <w>x<h>` writes n frames at a fixed time step as PNG files. The option `PROJECT_RUNNER` builds it. In the editor, the Game menu runs the level that is open, with its unsaved changes (F5), or the project (F6), and stops it (F8); the game is a process of its own, and its output shows in the Console window. The inspector's Script section edits a node's script, with syntax colours; a run saves the changed scripts, and a script's error is marked at its line (a double-click on it in the Console opens the line). The text editor is ImGuiColorTextEdit (`extern/imguicolortextedit`, MIT), linked only to CGEditor. The game's folder is the editor's working directory; "Make this level the main level" makes a project file. An import writes the project's settings into the project file (from a Godot project its main scene, window and input map) and keeps a record in `imports.json`: importing the same source again removes the files it no longer writes, and leaves other files and settings changed by hand alone.
* Video (`Engine/video`): `CGE::Video` plays MPEG-1 with MP2 sound (pl_mpeg) and Ogg Theora with Vorbis (libtheora), the pictures as RGBA timed by the sound, which goes through an `AudioStream`; `CGE::VideoDecoder` decodes them on their own.
* The Adventure's sound goes through the engine's audio on every platform, and its videos (`playavi`, `playvideo`) through `CGE::Video`. The StoryDesigner converts other videos (AVI with any codec, WMV, MPEG-2) into Ogg Theora when they are added or when the game is packed, with `videoconv.exe` (`Adventure/Designer/videoconv`, a 32-bit program next to `StoryDesigner.exe`, which decodes with Windows' own codecs: Media Foundation, and Video for Windows for Cinepak and the like). Flash animations (`playswf`) play as before.

## Using the engine from another project
Add the engine with `add_subdirectory()` and link the `CGE::Engine` target. It carries the include directories, definitions and the C++20 requirement:

```cmake
add_subdirectory(../captainsengine cge)
add_executable(mygame WIN32 main.cpp)
target_link_libraries(mygame PRIVATE CGE::Engine)
cge_copy_runtime(mygame)                   # copies CGE.dll next to the .exe after building
cge_install_runtime(mygame mygame)         # installs the engine library with the application
# on the web: the page with the files the application reads (<source>@<path>); nothing elsewhere
cge_web_application(mygame PRELOAD engine.ini@engine.ini assets@assets)
```

The engine's own projects (Adventure, OSMRacer, Torchdelve, the editor, the runner) are switched off when the engine isn't the top-level project. `cge_install_runtime` puts the engine library next to the executable on Windows, and into `lib/` (found through an `$ORIGIN/lib` RPATH) on Linux; on the web it installs the page's `.js`, `.wasm` and `.data` files. `cge_web_package(name <source>@<path>... [DESTINATION dir])` makes a data package for web pages.

Engine classes and functions that applications use must be marked `CGE_API` (from `<cge_export.h>`). On Linux the library is built with hidden visibility, so anything else isn't visible to applications.

## How to use the Engine
Have a look at my [Wiki](https://github.com/captain-mayhem/captainsengine/wiki/Captains-Game-Engine).
