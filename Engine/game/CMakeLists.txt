SET(PRE game)

# running a game made in the editor: its project file, and the levels it plays
SET(Engine_game_SRCS
	${PRE}/game.cpp
	${PRE}/input.cpp
	${PRE}/luamath.cpp
	${PRE}/project.cpp
	${PRE}/scripts.cpp)

SET(Engine_game_HDRS
	${PRE}/game.h
	${PRE}/input.h
	${PRE}/project.h
	${PRE}/scripts.h)

# only for the files here
SET(Engine_game_internal_HDRS
	${PRE}/luamath.h)

cge_install_sdk(FILES ${Engine_game_HDRS} DESTINATION Engine/include/${PRE})
