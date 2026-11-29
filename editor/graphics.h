#ifndef GRAPHIC_H
#define GRAPHIC_H

#include <map>
#include <memory>
#include <string>
#include <vector>
#include "math/matrix.h"
#include "math/ray.h"
#include "system/engine.h"
#include "renderer/level.h"
#include "renderer/objecttypes.h"
#include "camera.h"

namespace CGE{
  namespace Gfx{
    class DrawContext;
  }
  class AnimationPlayer;
  class ModelFile;
  class RenderTechnique;
}

//! the edited level, its view and its history
/*! The level's scene is drawn into the whole window; ImGui's windows are
    docked around it. The scene may also hold an old scene file's meshes
    and models (loadScene), which the level leaves alone and the level file
    doesn't keep. */
class Graphic{
public:
  ~Graphic();
  static void init();
  static void render();
  static void resize(int width, int height);
  inline static Graphic* instance() {return gra_;}
  inline static void release() {SAFE_DELETE(gra_);}

  // --- the level ---
  CGE::Level& getLevel() {return mLevel;}
  //! the level's scene, with an old scene file's models
  CGE::Scene& getScene() {return mLevel.getScene();}
  //! true for the files Level::addModel takes (.gltf, .glb, .obj)
  static bool isModelFile(const std::string& filename);
  //! true for image files (.png, .jpg, ...)
  static bool isImageFile(const std::string& filename);
  //! true for level files (.json)
  static bool isLevelFile(const std::string& filename);
  //! true for a JSON file of object types (see ObjectTypes), read to see
  static bool isTypesFile(const std::string& filename);
  //! an empty level, with no file
  void newLevel();
  //! opens a level file; false (and a message) if it can't
  bool openLevel(const std::string& filename);
  //! saves the level into its file (filename empty) or another; false (and a message) if it can't
  bool saveLevel(const std::string& filename = "");
  //! the level's file; empty for a new one
  const std::string& getLevelFile() const {return mLevelFile;}
  //! changed since it was opened or saved
  bool isModified() const {return mHistoryPos != mSavedPos;}

  //! adds a copy of a model file to the level, selected; at the point if given, else in front of the camera
  /*! keep: kept in the history as a change (else the caller does it). */
  CGE::SceneNode* addModelFile(const std::string& filename, const CGE::Vec3f* at = nullptr, bool keep = true);
  //! adds a plain node, or a light, selected, in front of the camera (below the selection with child)
  CGE::SceneNode* addEmpty(bool child);
  CGE::SceneNode* addLight(CGE::Light::Type type);
  //! adds a camera, selected, where the view is and looking as it does
  CGE::SceneNode* addCamera();
  //! adds an object of a game's type (getTypes), selected: a copy of the type's model, or a plain node
  CGE::SceneNode* addObject(const std::string& type, const CGE::Vec3f* at = nullptr);

  // --- the game's object types ---
  //! the types of the level's types file (Level::getTypesFile)
  const CGE::ObjectTypes& getTypes() const {return mTypes;}
  //! the level's objects are of the types of this file (empty: none) from now on; false (and a message) if it can't be read
  bool setTypesFile(const std::string& file);
  //! reads the level's types file again; false (and a message) if it can't
  bool reloadTypes();
  //! duplicates the selection, which the copy becomes
  void duplicateSelection();
  //! deletes the selection
  void deleteSelection();

  // --- history ---
  //! keeps the level as it is now, after a change, so that it can be undone
  void commit();
  void undo();
  void redo();
  bool canUndo() const {return mHistoryPos > 0;}
  bool canRedo() const {return mHistoryPos+1 < (int)mHistory.size();}

  // --- the selection ---
  //! the selected node (a level node, or an old scene's model); nullptr for none
  void setCurrNode(CGE::SceneNode* node) {currNode_ = node;}
  CGE::SceneNode* getCurrNode() const {return currNode_;}
  //! the selected node if it is an old scene's model (with attributes and textures), else nullptr
  CGE::Model* getCurrModel() const;
  //! the glTF model a node of the level is a copy of; nullptr for other nodes
  CGE::ModelFile* getModelFileOf(CGE::SceneNode* node) const;
  //! the animation player of a copy of a model file (made when first asked for); nullptr for other nodes
  CGE::AnimationPlayer* getPlayer(CGE::SceneNode* node);
  //! moves the camera so that the node is in view, and orbits around it then
  void frame(CGE::SceneNode* node);
  //! the view as a camera node sees it (its place, turn and field of view); the view before is kept for restoreView
  void lookThrough(CGE::SceneNode* camera);
  //! a camera node takes the view's place, turn and field of view
  void cameraFromView(CGE::SceneNode* camera);
  //! back to the view before lookThrough
  void restoreView();
  bool hasSavedView() const {return mSavedView.saved;}
  //! the box around the meshes at and below a node, in the world; false if it has none
  bool getBounds(CGE::SceneNode* node, CGE::Vec3f& lower, CGE::Vec3f& upper) const;

  // --- the view ---
  //! lights the scene from the camera while it has no lights of its own
  void setDefaultLights(bool on) {mDefaultLights = on;}
  bool hasDefaultLights() const {return mDefaultLights;}
  EditCam& getCam() { return mCam; }
  //! the camera's projection in OpenGL's convention
  CGE::Matrix getProjection() const;
  //! the ray through a pixel of the window, in the world
  CGE::Ray pickingRay(float x, float y) const;
  //! where a pixel's ray meets the plane y = height; false if it doesn't (in front of the camera)
  bool groundPoint(float x, float y, float height, CGE::Vec3f& point) const;
  //! the point a pixel of the window shows of a point in the world; false if it is behind the camera
  bool toScreen(const CGE::Vec3f& point, float& x, float& y) const;

  //! the last message for the user (e.g. why a file couldn't be loaded), empty if none
  const std::string& getMessage() const {return mMessage;}
  void setMessage(const std::string& message) {mMessage = message;}

  // --- old scene files (Torchdelve's levels) ---
  //! add a mesh to the scene's meshes
  void addMesh(std::string filename);
  //! add a model of a mesh of the scene, selected
  void addModel(unsigned int idx);
  //! add a texture to the scene's textures
  void addTexture(const std::string& filename);
  //! adds the meshes, textures, lights and models of an old scene file
  void loadScene(const std::string& filename);
  //! the old scene file's name
  inline void setFilename(std::string filename) {filename_ = filename;}
  inline std::string getFilename() {return filename_;}
  //! the scene's nodes that aren't the level's (an old scene's models)
  std::vector<CGE::SceneNode*> getOtherNodes() const;
  //! takes a copy of an old scene's model, selected
  void copyNode(CGE::SceneNode* node);
  //! removes an old scene's model and deletes it
  void deleteNode(CGE::SceneNode* node);
protected:
  //! Constructor
  Graphic();
  //! the render method
  void render_();
  //! the resize method
  void resize_(int width, int height);
  //! the grid on the ground (y = 0), around the point the camera orbits
  void drawGrid(CGE::Gfx::DrawContext& ctx);
  //! the level as JSON, and the selection as the way to it (the indices of the level nodes from the top)
  struct Snapshot{
    std::string level;
    std::vector<int> selection;
  };
  Snapshot snapshot() const;
  void restore(const Snapshot& snapshot);
  //! the place in front of the camera, on the grid
  CGE::Vec3f placeInFront() const;
  //! reads the types of the level's types file if it isn't the one read; with a message if it can't
  bool syncTypes();
  //! the view before lookThrough
  struct SavedView{
    bool saved = false;
    CGE::Matrix trafo;
    float fov = 60;
    float nearDist = 0.01f;
    float farDist = 1000;
    float orbitDistance = 10;
  };
  //! the instance
  static Graphic* gra_;
  //! the camera
  EditCam mCam;
  //! the level, with its scene
  CGE::Level mLevel;
  //! the level's file
  std::string mLevelFile;
  //! the types of the level's types file, and the file they were read from
  CGE::ObjectTypes mTypes;
  std::string mTypesRead;
  SavedView mSavedView;
  //! the animation players of the copies of model files, which they move
  std::map<CGE::SceneNode*, std::unique_ptr<CGE::AnimationPlayer>> mPlayers;
  //! the level after each change; mHistoryPos is the current one, mSavedPos the saved one (-1: none)
  std::vector<Snapshot> mHistory;
  int mHistoryPos;
  int mSavedPos;
  //! the selected node
  CGE::SceneNode* currNode_;
  //! light from the camera while the scene has no lights
  bool mDefaultLights;
  //! for the user
  std::string mMessage;
  //! the filename of the loaded old scene
  std::string filename_;
  //! the rendering technique
  CGE::RenderTechnique* mTechnique;
};

#endif
