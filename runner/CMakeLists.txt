# CGERunner, the program that runs a game made in the editor: started by the
# editor's Run, and what a game ships
cge_add_application(CGERunner WIN32 main.cpp)
target_link_libraries(CGERunner PRIVATE CGE::Engine)

cge_copy_runtime(CGERunner)
if (NOT ANDROID AND NOT EMSCRIPTEN)
	# engine.ini and the fonts next to the program, so that the editor can
	# start it from the build folder, too
	add_custom_command(TARGET CGERunner POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_CURRENT_SOURCE_DIR}/engine.ini $<TARGET_FILE_DIR:CGERunner>
		COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CGE_FONTS_DIR} $<TARGET_FILE_DIR:CGERunner>/fonts
	)
	set_property(TARGET CGERunner APPEND PROPERTY LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/engine.ini)
endif()

# what the editor's export knows the runner by (runner.json), and what it takes
# along: installed, and next to the program in the build folder. Not there on
# Linux, where the program in the build folder finds the engine by the
# build's paths: only the installed one can be exported
set(export_dir ${CMAKE_CURRENT_BINARY_DIR}/export)
set(threads false)
if (CGE_WEB_THREADS)
	set(threads true)
endif()
file(CONFIGURE OUTPUT ${export_dir}/runner.json
	CONTENT "{\"format\": \"CGE runner\", \"platform\": \"${OS}\", \"cpu\": \"${CPU}\", \"threads\": ${threads}}\n"
)
configure_file(${CaptainsEngine_SOURCE_DIR}/LICENSE ${export_dir}/LICENSE.txt COPYONLY)
set(export_files ${export_dir}/runner.json ${export_dir}/LICENSE.txt)
if (WIN32)
	# the C++ runtime, which not every Windows has
	set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP ON)
	include(InstallRequiredSystemLibraries)
	list(APPEND export_files ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS})
elseif (EMSCRIPTEN)
	configure_file(${CGE_WEB_SHELL} ${export_dir}/shell.html COPYONLY)
	configure_file(engine.ini ${export_dir}/engine.ini COPYONLY)
	list(APPEND export_files ${export_dir}/shell.html ${export_dir}/engine.ini)
endif()
if (WIN32 OR EMSCRIPTEN)
	add_custom_command(TARGET CGERunner POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different ${export_files} $<TARGET_FILE_DIR:CGERunner>
	)
	set_property(TARGET CGERunner APPEND PROPERTY LINK_DEPENDS ${export_files})
endif()

# on the web the game comes as a data package (?data=<name>, cge_web_package)
# with its files at the root, or as game.zip
cge_web_application(CGERunner PRELOAD engine.ini@engine.ini ${CGE_FONTS_DIR}@fonts)

install(TARGETS CGERunner RUNTIME DESTINATION CGERunner LIBRARY DESTINATION CGERunner)
cge_install_runtime(CGERunner CGERunner)
if (NOT ANDROID)
	install(FILES ${export_files} DESTINATION CGERunner)
endif()
if (NOT EMSCRIPTEN)
	install(FILES engine.ini DESTINATION CGERunner)
endif()
