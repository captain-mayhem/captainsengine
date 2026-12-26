# ImGuiColorTextEdit (MIT, https://github.com/goossens/ImGuiColorTextEdit, the
# maintained fork; TextEditor.*, TextEditorLanguages.h, languages/ and LICENSE
# of version 1.93.1, commit 17981ba721317e27b84f5c0e1db7b9c53a1cdb55): a text
# editor with syntax colours, drawn with ImGui. CGEditor shows the games' Lua
# scripts with it. Only programs that link it have it, not the engine; they
# use the engine's ImGui.
add_library(imguicolortextedit STATIC EXCLUDE_FROM_ALL
	TextEditor.cpp
	TextEditor.h
	TextEditorLanguages.h
)
target_include_directories(imguicolortextedit SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# not IMGUI_API, which imports from the engine library
target_compile_definitions(imguicolortextedit PUBLIC TEXTEDITOR_API=)
target_link_libraries(imguicolortextedit PUBLIC CGE::Engine)
