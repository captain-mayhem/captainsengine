# CGEditor, the 3D level editor (the folder is editor/)
SET(editor_SRCS
	camera.cpp
	commandline.cpp
	editor.cpp
	graphics.cpp
	main.cpp
	menu.cpp
	run.cpp
	scripteditor.cpp)

SET(editor_HDRS
	camera.h
	commandline.h
	editor.h
	graphics.h
	menu.h
	run.h
	scripteditor.h)

if (OS STREQUAL "android")
add_library(CGEditor SHARED
${editor_SRCS} ${editor_HDRS})
else()
ADD_EXECUTABLE(CGEditor ${editor_SRCS} ${editor_HDRS})
endif()

TARGET_LINK_LIBRARIES(CGEditor PRIVATE CGE::Engine imguicolortextedit)

IF (${OS} STREQUAL "windows")
SET_TARGET_PROPERTIES(CGEditor PROPERTIES WIN32_EXECUTABLE TRUE)
ENDIF (${OS} STREQUAL "windows")

cge_copy_runtime(CGEditor)
# Run starts it
if (TARGET CGERunner)
	add_dependencies(CGEditor CGERunner)
endif()
INSTALL(TARGETS CGEditor RUNTIME DESTINATION CGEditor LIBRARY DESTINATION CGEditor)
cge_install_runtime(CGEditor CGEditor)
# an example of a game's object types (Level window, Game object types)
INSTALL(FILES engine.ini objecttypes.json DESTINATION CGEditor)
