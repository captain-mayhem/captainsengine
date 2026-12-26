SET(PRE physics)

# bodies that collide, fall and are driven, on Jolt Physics (extern/jolt), whose types stay in the .cpp file
SET(Engine_physics_SRCS
	${PRE}/physicsworld.cpp)

SET(Engine_physics_HDRS
	${PRE}/bodies.h
	${PRE}/physicsworld.h)

cge_install_sdk(FILES ${Engine_physics_HDRS} DESTINATION Engine/include/${PRE})
