SET(PRE input)

SET(Engine_input_SRCS
	${PRE}/keyboard.cpp
	${PRE}/keynames.cpp
	${PRE}/mouse.cpp
	${PRE}/touch.cpp)

SET(Engine_input_HDRS
	${PRE}/keyboard.h
	${PRE}/mouse.h
	${PRE}/touch.h
)

cge_install_sdk(FILES ${Engine_input_HDRS} DESTINATION Engine/include/${PRE})