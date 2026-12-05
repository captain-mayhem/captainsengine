#ifndef CGE_GL_API_H
#define CGE_GL_API_H

// The OpenGL API of the GL backend: glad (OpenGL 4.6, loaded as far as the
// context goes) on desktop, the OpenGL ES 3.2 headers on Android (the
// functions after 3.0 are only called when the context has them) and the
// OpenGL ES 3.0 headers on the web (WebGL 2). Only the backend's own files
// include it. CGE_GL_COMPUTE marks the builds that can have compute shaders.

#if defined(ANDROID)
#include <GLES3/gl32.h>
#define CGE_GLES 1
#define CGE_GL_COMPUTE 1
#elif defined(__EMSCRIPTEN__)
#include <GLES3/gl3.h>
#define CGE_GLES 1
#else
#define CGE_GL_COMPUTE 1
#include <glad/gl.h>
#endif

#endif
