SET(PRE import)

# readers of other engines' project files, for the editor's import
SET(Engine_import_SRCS
	${PRE}/unreal/importer.cpp
	${PRE}/unreal/levelimport.cpp
	${PRE}/unreal/levelimport.h
	${PRE}/unreal/meshdescription.cpp
	${PRE}/unreal/package.cpp)

SET(Engine_import_HDRS
	${PRE}/unreal/importer.h
	${PRE}/unreal/meshdescription.h
	${PRE}/unreal/package.h)

cge_install_sdk(FILES ${Engine_import_HDRS} DESTINATION Engine/include/${PRE}/unreal)
