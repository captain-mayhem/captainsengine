SET(PRE renderpass)

SET(Engine_renderpass_SRCS
	${PRE}/EnvironmentPass.cpp
	${PRE}/Forward.cpp
	${PRE}/LightPrepass.cpp
	${PRE}/ShadowMaps.cpp
	${PRE}/Technique.cpp
)

SET(Engine_renderpass_HDRS
	${PRE}/EnvironmentPass.h
	${PRE}/Forward.h
	${PRE}/LightPrepass.h
	${PRE}/ShadowMaps.h
	${PRE}/Technique.h
)

cge_install_sdk(FILES ${Engine_renderpass_HDRS} DESTINATION Engine/include/${PRE})