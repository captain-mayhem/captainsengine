# xatlas (Jonathan Young, MIT; https://github.com/jpcy/xatlas,
# source/xatlas/xatlas.* of commit f700c7790aaa030e794b52ba7791a05c085faf0c,
# 2022-07-25): unwraps meshes into charts and packs them, for the lightmaps'
# texture coordinates (mesh/lightmapuv.cpp). Without threads on the web,
# whose builds may have none.
add_library(xatlas STATIC
	${CMAKE_CURRENT_SOURCE_DIR}/xatlas.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/xatlas.h
)
target_include_directories(xatlas PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
set_target_properties(xatlas PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (EMSCRIPTEN)
	target_compile_definitions(xatlas PRIVATE XA_MULTITHREADED=0)
endif()
cge_extern_defaults(xatlas)
