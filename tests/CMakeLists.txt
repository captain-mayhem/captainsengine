# Unit tests of the engine library (googletest), run with ctest.
# They need no window and no graphics, so they also run on CI machines; the
# OpenGL tests (test_glcontext.cpp, test_gldevice.cpp) skip themselves there.

add_executable(cge_tests
	main.cpp
	test_animation.cpp
	test_assets.cpp
	test_audio.cpp
	test_drawing.cpp
	test_effects.cpp
	test_export.cpp
	test_fbxfile.cpp
	test_game.cpp
	test_godotimport.cpp
	test_godotresource.cpp
	test_filesystem.cpp
	test_glcontext.cpp
	test_gldevice.cpp
	test_images.cpp
	test_imgui.cpp
	test_input.cpp
	test_json.cpp
	test_level.cpp
	test_lightbaker.cpp
	test_lightmaps.cpp
	test_lightprobes.cpp
	test_modelfile.cpp
	test_modelwriter.cpp
	test_particles.cpp
	test_physics.cpp
	test_renderdevice.cpp
	test_screentransition.cpp
	test_services.cpp
	test_scripts.cpp
	test_settings.cpp
	test_shadows.cpp
	test_skin.cpp
	test_sprites.cpp
	test_text.cpp
	test_unrealimport.cpp
	test_unrealpackage.cpp
	test_userdirs.cpp
	test_video.cpp
	test_zip.cpp
	testenv.h
	testwindow.h
)
target_link_libraries(cge_tests PRIVATE CGE::Engine GTest::gtest)
# the audio tests encode Ogg Vorbis themselves (the engine has its own decoder)
target_link_libraries(cge_tests PRIVATE vorbisenc)
# the video tests encode Theora themselves
target_link_libraries(cge_tests PRIVATE theoraenc)
# the test files are read from the source tree, independent of the working directory
target_compile_definitions(cge_tests PRIVATE CGE_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/data")
# the engine's folder and its fonts, for the Font and ScreenText tests
target_compile_definitions(cge_tests PRIVATE CGE_TEST_ENGINE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../Engine" CGE_TEST_FONTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../Engine/fonts")
# a shader folder compiled in, for ShaderLibrary::addFiles
cge_embed_shaders(cge_tests ${CMAKE_CURRENT_SOURCE_DIR}/data/embedded test/ registerTestShaders)
# CGE.dll and the render backend plugins next to the executable
cge_copy_runtime(cge_tests)

include(GoogleTest)
# PRE_TEST: the tests are listed when ctest runs, after CGE.dll was copied.
# TIMEOUT: a test that hangs fails after two minutes, with its name, instead of
# holding the CI job until GitHub's six hours run out (each takes seconds)
gtest_discover_tests(cge_tests DISCOVERY_MODE PRE_TEST PROPERTIES TIMEOUT 120)
