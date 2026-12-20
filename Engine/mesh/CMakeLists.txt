SET(PRE mesh)

SET(Engine_mesh_SRCS
	${PRE}/animation.cpp
	${PRE}/fbxfile.cpp
	${PRE}/gltfwriter.cpp
	${PRE}/lightmapuv.cpp
	${PRE}/mesh.cpp
	${PRE}/model.cpp
	${PRE}/modelfile.cpp
	${PRE}/SimpleMesh.cpp
	${PRE}/triangle.cpp)

# GCC (15, -O3) follows cgltf_write's path for a null buffer, which it allows
# when the size is asked for, into snprintf and warns about the null pointer
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	set_source_files_properties(${PRE}/gltfwriter.cpp PROPERTIES COMPILE_OPTIONS -Wno-format-truncation)
endif()

SET(Engine_mesh_HDRS
	${PRE}/animation.h
	${PRE}/skin.cpp
	${PRE}/skin.h
	${PRE}/mesh.h
	${PRE}/model.h
	${PRE}/modelfile.h
	${PRE}/SimpleMesh.h
	${PRE}/triangle.h)

cge_install_sdk(FILES ${Engine_mesh_HDRS} DESTINATION Engine/include/${PRE})