#ifndef EDITOR_H
#define EDITOR_H

#include <map>
#include "system/engine.h"
#include "math/vector.h"

namespace CGE{
class Arcball;
}

//! the editor's settings and the camera's control by mouse and keys
class Editor{
public:
  //The editing planes of the arrow keys
  enum Plane{
    XZ,
    XY,
    YZ
  };
  //! what the gizmo does (keys W, E, R)
  enum class Gizmo{
    Translate,
    Rotate,
    Scale,
  };
  //! the attributes of an old scene's models (Torchdelve's levels, see tdmExport)
  enum Attribs{
    GROUND = 1000,
    WALL = 1001,
    STARTPOS = 1002,
    DOOR = 1003,
    WALLPART = 1004,
    MONSTER = 1005,
    FURNITURE = 1006,
    OVERLAY = 1007,
    SCRIPT = 1008,
  };
  ~Editor();
  static void init();
  inline static Editor* instance() {return edi_;}
  inline static void release() {SAFE_DELETE(edi_);}
  static void keypress(int key);
  //! the camera: the right button orbits, the middle one pans, the wheel moves towards the point orbited
  /*! While the right button is held, W, A, S, D, Q and E fly. Only
      while the mouse isn't over one of ImGui's windows. */
  void update();
  //! get grid offset (of an old scene's new models)
  inline float getGridOffset() const {return gridOffset_;}
  //! set the edit plane of the arrow keys
  inline void setEditPlane(Plane p) {editPlane_ = p;}
  inline Plane getEditPlane() const {return editPlane_;}
  //! get the string to an attribute
  std::string attribString(int attrib);
  //! get the attribute to a string
  int attribValue(const std::string& attrib);
  //! the grid's step: the arrow keys' and the snapping's
  inline void setGridStep(float step) {gridStep_=step;}
  inline float getGridStep() const {return gridStep_;}
  //! the rotation's snapping in degrees, and the scale's
  void setAngleStep(float degrees) {mAngleStep = degrees;}
  float getAngleStep() const {return mAngleStep;}
  void setScaleStep(float step) {mScaleStep = step;}
  float getScaleStep() const {return mScaleStep;}
  //! the gizmo snaps to the steps (Ctrl swaps it while dragging)
  void setSnap(bool snap) {mSnap = snap;}
  bool getSnap() const {return mSnap;}
  //! the point on the grid if snapping is on (x and z), else the point
  CGE::Vec3f snapPoint(const CGE::Vec3f& point) const;
  void setGizmo(Gizmo gizmo) {mGizmo = gizmo;}
  Gizmo getGizmo() const {return mGizmo;}
  //! the gizmo in the node's axes, or the world's
  void setLocal(bool local) {mLocal = local;}
  bool isLocal() const {return mLocal;}
  //! scaling changes the three axes together
  void setUniform(bool uniform) {mUniform = uniform;}
  bool isUniform() const {return mUniform;}
  //! show the grid
  void setShowGrid(bool show) {mShowGrid = show;}
  bool getShowGrid() const {return mShowGrid;}
  //! add model to load at startup
  inline void addStartupModel(std::string const& name){ mLoadModels.push_back(name); }
  //! set an old scene to load at startup
  inline void setStartupScene(std::string const& name) { mLoadScene = name; }
  //! set a level to open at startup
  inline void setStartupLevel(std::string const& name) { mLoadLevel = name; }
  //! startup after renderer is initialized
  void startup();
protected:
  //! Constructor
  Editor();
  //! key press
  void _keypress(int key);
  //! moves or turns the selection by the arrow keys
  void step(int dx, int dy);
  //! the instance
  static Editor* edi_;
  //! the arcball
  CGE::Arcball* arcball_;
  //! the last position
  CGE::Vector2D lastPos_;
  //! the grid offset
  float gridOffset_;
  //! the grid step
  float gridStep_;
  //! the rotation step of the arrow keys
  float rotationStep_;
  float mAngleStep;
  float mScaleStep;
  bool mSnap;
  Gizmo mGizmo;
  bool mLocal;
  bool mUniform;
  bool mShowGrid;
  //! the editing plane
  Plane editPlane_;
  //! convert value to attribute
  std::map <int,std::string> vToa_;
  //! convert attribute to value
  std::map <std::string,int> aTov_;
  //! models to load at startup
  std::vector<std::string> mLoadModels;
  //! scene to load at startup
  std::string mLoadScene;
  //! level to open at startup
  std::string mLoadLevel;
  //! the right button turns the camera (started over the view)
  bool mOrbiting;
  bool mPanning;
};

#endif
