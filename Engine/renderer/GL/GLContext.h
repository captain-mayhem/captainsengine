#ifndef CGE_GL_CONTEXT_H
#define CGE_GL_CONTEXT_H

#include <memory>

#include "../gfxtypes.h"

namespace CGE{
namespace Gfx{

//! an OpenGL version
struct GLVersion{
  int major;
  int minor;
};

//! the desktop core-profile versions the contexts try, newest first: 4.6 is
//! the goal, 4.3 has compute shaders, 3.3 is the minimum
const GLVersion GL_VERSIONS[] = {{4, 6}, {4, 5}, {4, 4}, {4, 3}, {4, 2}, {4, 1}, {4, 0}, {3, 3}};

//! An OpenGL context on a window, created by the GL backend
/*! One implementation per platform: WGL (Windows), EGL on X11 (Linux) and
    EGL with OpenGL ES (Android). On desktop it is the newest core-profile
    context of GL_VERSIONS the driver can create. */
class GLContext{
public:
  //! the context implementation of this platform
  static std::unique_ptr<GLContext> create();
  virtual ~GLContext() {}
  //! X11 only: see RenderDevice::chooseX11Visual
  virtual unsigned long chooseX11Visual(void* display, int screen, const DeviceDesc& desc) {return 0;}
  //! creates the context, makes it current and returns the drawable size
  virtual bool init(const NativeWindow& window, const DeviceDesc& desc, int& width, int& height) = 0;
  //! releases and destroys the context
  virtual void shutdown() = 0;
  virtual void swapBuffers() = 0;
  //! 1 waits for the vertical blank, 0 doesn't
  virtual void setSwapInterval(int interval) = 0;
  //! a GL function of the current context, for glad
  virtual void* getProcAddress(const char* name) = 0;
  //! Android: the window goes away; the context and its objects stay
  virtual void releaseWindow() {}
  //! Android: makes the context current on a new window and returns its
  //! size; false if that isn't possible (e.g. the context was lost)
  virtual bool attachWindow(const NativeWindow& window, int& width, int& height) {return false;}
  //! Android: the context and all its objects are gone (EGL_CONTEXT_LOST)
  virtual bool isLost() const {return false;}
};

}
}

#endif
