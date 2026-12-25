SET(PRE game)

# running a game made in the editor: its project file, and the levels it plays
SET(Engine_game_SRCS
	${PRE}/game.cpp
	${PRE}/project.cpp)

SET(Engine_game_HDRS
	${PRE}/game.h
	${PRE}/project.h)

cge_install_sdk(FILES ${Engine_game_HDRS} DESTINATION Engine/include/${PRE})
