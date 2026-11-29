# ImGuizmo (MIT, https://github.com/CedricGuillemet/ImGuizmo, src/ImGuizmo.*
# of commit 5b473bc30438dc128520b90b688745bca85c4a91): the gizmos that move,
# turn and scale things in a 3D view, drawn with ImGui. Like ImGui itself it
# is compiled into the engine library and exported from it (IMGUI_API), so an
# application uses the engine's ImGui context; include <imgui.h> before
# <ImGuizmo.h>.
add_library(imguizmo INTERFACE)
target_sources(imguizmo INTERFACE
	${CMAKE_CURRENT_SOURCE_DIR}/ImGuizmo.cpp
	${CMAKE_CURRENT_SOURCE_DIR}/ImGuizmo.h
)
target_include_directories(imguizmo INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
