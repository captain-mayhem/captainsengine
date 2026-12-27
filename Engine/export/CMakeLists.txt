SET(PRE export)

# making a program of a game made in the editor, for the editor's export
SET(Engine_export_SRCS
	${PRE}/exporter.cpp
	${PRE}/icon.cpp)

SET(Engine_export_HDRS
	${PRE}/exporter.h)

# only for the files here
SET(Engine_export_internal_HDRS
	${PRE}/icon.h)

cge_install_sdk(FILES ${Engine_export_HDRS} DESTINATION Engine/include/${PRE})
