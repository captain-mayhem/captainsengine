SET(PRE game)

# running a game made in the editor: its project file, and the levels it plays with their scripts, physics and sounds
SET(Engine_game_SRCS
	${PRE}/game.cpp
	${PRE}/input.cpp
	${PRE}/luamath.cpp
	${PRE}/physics.cpp
	${PRE}/project.cpp
	${PRE}/scripts.cpp
	${PRE}/sounds.cpp)

SET(Engine_game_HDRS
	${PRE}/game.h
	${PRE}/input.h
	${PRE}/physics.h
	${PRE}/project.h
	${PRE}/scripts.h
	${PRE}/sounds.h)

# only for the files here
SET(Engine_game_internal_HDRS
	${PRE}/luamath.h)

cge_install_sdk(FILES ${Engine_game_HDRS} DESTINATION Engine/include/${PRE})
