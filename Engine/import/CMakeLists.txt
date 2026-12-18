SET(PRE import)

# readers of other engines' project files, for the editor's import
SET(Engine_import_SRCS
	${PRE}/importer.cpp
	${PRE}/unreal/importer.cpp
	${PRE}/unreal/levelimport.cpp
	${PRE}/unreal/levelimport.h
	${PRE}/unreal/meshdescription.cpp
	${PRE}/unreal/package.cpp)

SET(Engine_import_unreal_HDRS
	${PRE}/unreal/importer.h
	${PRE}/unreal/meshdescription.h
	${PRE}/unreal/package.h)

SET(Engine_import_HDRS
	${PRE}/importer.h
	${Engine_import_unreal_HDRS})

cge_install_sdk(FILES ${PRE}/importer.h DESTINATION Engine/include/${PRE})
cge_install_sdk(FILES ${Engine_import_unreal_HDRS} DESTINATION Engine/include/${PRE}/unreal)
