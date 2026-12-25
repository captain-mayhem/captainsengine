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

# on the web the game comes as a data package (?data=<name>, cge_web_package)
# with its files at the root, or as game.zip
cge_web_application(CGERunner PRELOAD engine.ini@engine.ini ${CGE_FONTS_DIR}@fonts)

install(TARGETS CGERunner RUNTIME DESTINATION CGERunner LIBRARY DESTINATION CGERunner)
cge_install_runtime(CGERunner CGERunner)
if (NOT EMSCRIPTEN)
	install(FILES engine.ini DESTINATION CGERunner)
endif()
