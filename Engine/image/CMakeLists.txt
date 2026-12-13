SET(PRE image)

SET(Engine_image_SRCS
	${PRE}/image.cpp
	${PRE}/loader.cpp
	${PRE}/pngwriter.cpp
	${PRE}/tiff.cpp
)

SET(Engine_image_HDRS
	${PRE}/image.h
	${PRE}/loader.h
)

cge_install_sdk(FILES ${Engine_image_HDRS} DESTINATION Engine/include/${PRE})