#ifndef MOUSE_H
#define MOUSE_H

#include <cge_export.h>

#include "../system/engine.h"
#include "../math/vector.h"

#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef MB_RIGHT
#define MB_LEFT MK_LBUTTON
#define MB_MIDDLE MK_MBUTTON
#define MB_RIGHT MK_RBUTTON
#define MB_CTRL MK_CONTROL
#define MB_SHIFT MK_SHIFT
#endif
#ifdef LINUX
//X11's Button1 to Button3, ControlMask and ShiftMask, without its header: that defines None, Always and the like as macros
#define MB_LEFT 1
#define MB_MIDDLE 2
#define MB_RIGHT 3
#define MB_CTRL 4
#define MB_SHIFT 1
#endif
#if defined(__EMSCRIPTEN__)
//button numbers and state bits at once, like Windows' MK_ values
#define MB_LEFT 1
#define MB_RIGHT 2
#define MB_SHIFT 4
#define MB_CTRL 8
#define MB_MIDDLE 16
#endif
#if defined(ANDROID)
//button numbers and state bits at once, as on the web
#define MB_LEFT 1
#define MB_RIGHT 2
#define MB_SHIFT 4
#define MB_CTRL 8
#define MB_MIDDLE 16
#endif

namespace Input{

  class CGE_API Mouse{
  public:
    ~Mouse();
    static void init(bool hasGraphics);
    inline static Mouse* instance() {return mouse_;}
    inline static void release() {SAFE_DELETE(mouse_);}
    void buttonDown(int x, int y, int button);
    void buttonUp(int x, int y, int button);
    void doubleClick(int x, int y, int button);
    //! a press on a platform without double-click messages: a double click
    //! when it is the second press of the same button within 0.5 s, otherwise
    //! a buttonDown (the release goes to buttonUp either way, as on Windows)
    void press(int x, int y, int button);
    void move(int x, int y, int buttons);
    void wheel(int x, int y, int delta);
    //! get the position of the last click in virtual coordinates
    inline CGE::Vector2D getClickPos() {return clickPos_;}
    //! reset click position
    inline void resetMousePos() {clickPos_ = CGE::Vector2D(-1,-1);}
    //! was the last click on an ImGui window? (the application gets it anyway)
    inline bool isGuiClick() {return gui_click_;}
    //! show the cursor
    void showCursor(bool visible);
    //! keeps the mouse in the window, hidden, and reports how far it moves instead of where it is
    /*! IApplication::onMouseMotion gets the motion then, onMouseMove nothing.
        The mouse is free while another window has the focus. A browser only
        captures it after a click or a key press on the page, and lets it go
        with Escape; the next click captures it again. Nothing on Android. */
    void setCaptured(bool captured);
    inline bool isCaptured() const {return captured_;}
    //! the captured mouse moved by dx, dy window pixels (from the window code)
    void motion(double dx, double dy);
    //! the window got the focus or lost it (from the window code)
    void focus(bool focused);
    //! set the mouse position in virtual coordinates
    void setMousePos(int x, int y);
    //! is the mouse visible
    inline bool isMouseActive() {return mousePointer_;}
    //! is a button clicked
    bool isPressed(int button);
    //! get the position of the mouse in virtual coordinates
    inline CGE::Vector2D getMousePos() {return mousePos_;}
  protected:
    static Mouse* mouse_;
    Mouse();
    //! the position of the last click
    CGE::Vector2D clickPos_;
    //! the position of the mouse
    CGE::Vector2D mousePos_;
    //! was it a click on an ImGui window?
    bool gui_click_;
    //! is the mouse pointer present
    bool mousePointer_;
    //! is a mouse button pressed
    bool pressed_[3];
    //! the button of the last press that may start a double click, 0 for none
    int lastPressButton_;
    //! the time of that press
    double lastPressTime_;
    //! the mouse is captured, and whether the platform holds it now
    bool captured_;
    bool holding_;
    //! takes hold of the mouse or lets it go
    void hold(bool doit);
#ifdef LINUX
    //! app has graphics context
    bool graphics_;
    //! the invisible cursor (an X11 Cursor)
    unsigned long invCursor_;
#endif
  };

}

#endif
