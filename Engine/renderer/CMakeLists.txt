SET(PRE renderer)

SET(Engine_renderer_SRCS
	${PRE}/bvh.cpp
	${PRE}/camera.cpp
	${PRE}/drawcontext.cpp
	${PRE}/environment.cpp
	${PRE}/font.cpp
	${PRE}/flyups.cpp
	${PRE}/forms.cpp
	${PRE}/glow.cpp
	${PRE}/level.cpp
	${PRE}/light.cpp
	${PRE}/lightbaker.cpp
	${PRE}/lightmap.cpp
	${PRE}/lightprobes.cpp
	${PRE}/material.cpp
	${PRE}/nulldevice.cpp
	${PRE}/objecttypes.cpp
	${PRE}/particles.cpp
	${PRE}/renderdevice.cpp
	${PRE}/scene.cpp
	${PRE}/scenenode.cpp
	${PRE}/screentext.cpp
	${PRE}/screenshake.cpp
	${PRE}/shadows.cpp
	${PRE}/screentransition.cpp
	${PRE}/shaderlibrary.cpp
	${PRE}/spritebatch.cpp
	${PRE}/textureatlas.cpp
	${PRE}/textureloader.cpp
	${PRE}/uniformstream.cpp
)

SET(RENDERER_HDRS_CORE
	${PRE}/bvh.h
	${PRE}/camera.h
	${PRE}/drawcontext.h
	${PRE}/environment.h
	${PRE}/font.h
	${PRE}/flyups.h
	${PRE}/forms.h
	${PRE}/glow.h
	${PRE}/gfxtypes.h
	${PRE}/level.h
	${PRE}/light.h
	${PRE}/lightbaker.h
	${PRE}/lightmap.h
	${PRE}/lightprobes.h
	${PRE}/material.h
	${PRE}/nulldevice.h
	${PRE}/objecttypes.h
	${PRE}/particles.h
	${PRE}/renderbackend.h
	${PRE}/renderdevice.h
	${PRE}/scene.h
	${PRE}/scenenode.h
	${PRE}/screentext.h
	${PRE}/screenshake.h
	${PRE}/shadows.h
	${PRE}/screentransition.h
	${PRE}/shaderlibrary.h
	${PRE}/spritebatch.h
	${PRE}/textureatlas.h
	${PRE}/textureloader.h
	${PRE}/uniformstream.h
)

cge_install_sdk(FILES ${RENDERER_HDRS_CORE} DESTINATION Engine/include/${PRE} COMPONENT CGE)

# The built-in shaders (Engine/shaders/) are compiled into the engine library
# as string literals, regenerated when a shader file changes.
file(GLOB CGE_SHADER_FILES CONFIGURE_DEPENDS
	${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.glsl
	${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert
	${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag
)
set(CGE_BUILTIN_SHADERS_CPP ${CMAKE_CURRENT_BINARY_DIR}/generated/builtinshaders.cpp)
add_custom_command(OUTPUT ${CGE_BUILTIN_SHADERS_CPP}
	COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/shaders -DOUTPUT=${CGE_BUILTIN_SHADERS_CPP} -P ${CMAKE_CURRENT_SOURCE_DIR}/shaders/embed.cmake
	DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/embed.cmake ${CGE_SHADER_FILES}
	COMMENT "Embedding the built-in shaders"
)
set_source_files_properties(${CGE_SHADER_FILES} PROPERTIES HEADER_FILE_ONLY ON)
SET(Engine_renderer_SRCS
	${Engine_renderer_SRCS}
	${CGE_BUILTIN_SHADERS_CPP}
	${CGE_SHADER_FILES}
	${PRE}/builtinshaders.h
)
SOURCE_GROUP("shaders" FILES ${CGE_SHADER_FILES})

SET(Engine_renderer_HDRS
	${RENDERER_HDRS_CORE}
)
