SET(PRE mesh)

SET(Engine_mesh_SRCS
	${PRE}/animation.cpp
	${PRE}/fbxfile.cpp
	${PRE}/mesh.cpp
	${PRE}/model.cpp
	${PRE}/modelfile.cpp
	${PRE}/SimpleMesh.cpp
	${PRE}/triangle.cpp)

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