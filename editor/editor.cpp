#define _USE_MATH_DEFINES

#include <math.h>

#include "editor.h"
#include "graphics.h"

#include "math/arcball.h"
#include "math/ray.h"
#include "input/keyboard.h"
#include "input/mouse.h"
#include "mesh/model.h"
#include "system/file.h"

#include <imgui.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

TR_CHANNEL(CGE_Editor_Main);

using CGE::Vector2D;
using CGE::Vector3D;
using CGE::Matrix;
using CGE::Ray;
using CGE::Model;
using CGE::Filesystem;

Editor* Editor::edi_ = nullptr;

Editor::Editor(){
  TR_USE(CGE_Editor_Main);
  arcball_ = new CGE::Arcball();
  lastPos_ = Vector2D();
  gridStep_ = 1;
  gridOffset_ = 4;
  rotationStep_ = (float)M_PI/2.0f;
  mAngleStep = 15;
  mScaleStep = 0.1f;
  mSnap = true;
  mGizmo = Gizmo::Translate;
  mLocal = false;
  mUniform = true;
  mShowGrid = true;
  editPlane_ = XZ;
  mOrbiting = false;
  mPanning = false;
  //the attributes of an old scene's models, where they are used (Torchdelve's TDEditor folder)
  std::string path = Filesystem::getCwd();
  std::ifstream in((path+"/data/attributes.dat").c_str());
  if (!in){
    TR_INFO("no data/attributes.dat: the old scenes' attributes are numbers");
    return;
  }
  std::string attrib;
  char buffer[1024];
  while(in >> attrib){
    if (attrib[0] == '#'){
      in.getline(buffer, 1024);
      continue;
    }
    int value;
    in >> value;
    aTov_[attrib] = value;
    vToa_[value] = attrib;
  }
}

Editor::~Editor(){
  SAFE_DELETE(arcball_);
}

void Editor::init(){
  edi_ = new Editor();
  atexit(Editor::release);
}

void Editor::keypress(int key){
  edi_->_keypress(key);
}

CGE::Vec3f Editor::snapPoint(const CGE::Vec3f& point) const{
  if (!mSnap || gridStep_ <= 0)
    return point;
  return CGE::Vec3f(roundf(point.x/gridStep_)*gridStep_, point.y, roundf(point.z/gridStep_)*gridStep_);
}

void Editor::step(int dx, int dy){
  CGE::SceneNode* mdl = Graphic::instance()->getCurrNode();
  if (!mdl)
    return;
  Matrix oldMat = mdl->getTrafo();
  if (mGizmo != Gizmo::Rotate){
    //right and up in the plane: XZ is seen from above, so up is -z
    Vector3D translation;
    if (editPlane_ == XZ)
      translation = Vector3D(dx*gridStep_, 0, -dy*gridStep_);
    else if (editPlane_ == XY)
      translation = Vector3D(dx*gridStep_, dy*gridStep_, 0);
    else
      translation = Vector3D(0, dy*gridStep_, -dx*gridStep_);
    mdl->setTrafo(Matrix(Matrix::Translation, translation)*oldMat);
  }
  else{
    //up and left turn one way, down and right the other
    float angle = (dx != 0 ? -dx : dy)*rotationStep_;
    Vector3D axis = editPlane_ == XZ ? Vector3D(0,1,0) : editPlane_ == XY ? Vector3D(0,0,1) : Vector3D(1,0,0);
    mdl->setTrafo(oldMat*Matrix(Matrix::Rotation, axis, angle));
  }
  if (Graphic::instance()->getLevel().isLevelNode(mdl))
    Graphic::instance()->commit();
}

void Editor::_keypress(int key){
  //the keys are the view's only while ImGui doesn't take the keyboard (e.g. typing a name)
  if (ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard)
    return;
  //Ctrl and the letters are the menus' shortcuts (menu.cpp)
  if (ImGui::GetCurrentContext() && ImGui::GetIO().KeyCtrl)
    return;
  Graphic* gfx = Graphic::instance();
  //W, A, S, D fly while the right button is held
  bool flying = Input::Mouse::instance()->isPressed(MB_RIGHT);
  if (key == KEY_ESCAPE)
    gfx->setCurrNode(nullptr);
  if (key == KEY_F)
    gfx->frame(gfx->getCurrNode());
  if (!flying){
    if (key == KEY_W)
      mGizmo = Gizmo::Translate;
    if (key == KEY_E)
      mGizmo = Gizmo::Rotate;
    if (key == KEY_R)
      mGizmo = Gizmo::Scale;
    //the old keys: T moves, C copies
    if (key == KEY_T)
      mGizmo = Gizmo::Translate;
    if (key == KEY_C)
      gfx->duplicateSelection();
  }
  if (key == KEY_UP)
    step(0, 1);
  if (key == KEY_DOWN)
    step(0, -1);
  if (key == KEY_LEFT)
    step(-1, 0);
  if (key == KEY_RIGHT)
    step(1, 0);
  if (key == KEY_DELETE)
    gfx->deleteSelection();
}

void Editor::update(){
  if (!ImGui::GetCurrentContext())
    return;
  ImGuiIO& io = ImGui::GetIO();
  Vector2D pos = Input::Mouse::instance()->getMousePos();
  EditCam& cam = Graphic::instance()->getCam();
  //a drag that starts over the view is the view's, even if it goes over a window
  bool overView = !io.WantCaptureMouse;
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Right) && overView)
    mOrbiting = true;
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Right))
    mOrbiting = false;
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle) && overView)
    mPanning = true;
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle))
    mPanning = false;

  //the middle button moves the camera sideways, the point under the mouse staying under it
  if (mPanning){
    ImVec2 delta = io.MouseDelta;
    CGE::VirtualScreen& screen = CGE::Engine::instance()->getVirtualScreen();
    const CGE::Frustum& frustum = cam.getFrustum();
    float perPixel = 2.0f*cam.getOrbitDistance()*tanf(frustum.getAngle()*(float)M_PI/360.0f)/(float)screen.getWindowHeight();
    cam.pan((cam.getSide()*-delta.x+cam.getUp()*delta.y)*perPixel);
  }
  //the wheel moves a tenth of the way to the point the camera orbits
  if (overView && io.MouseWheel != 0)
    cam.moveForward(io.MouseWheel*cam.getOrbitDistance()*0.1f);
  //flying: a fifth of the distance to the point orbited per second, faster with Shift
  if (mOrbiting && !io.WantCaptureKeyboard){
    float speed = (std::max)(cam.getOrbitDistance(), 1.0f)*io.DeltaTime*(io.KeyShift ? 3.0f : 1.0f);
    CGE::Vec3f move;
    if (ImGui::IsKeyDown(ImGuiKey_W))
      move = move+cam.getForward();
    if (ImGui::IsKeyDown(ImGuiKey_S))
      move = move-cam.getForward();
    if (ImGui::IsKeyDown(ImGuiKey_D))
      move = move+cam.getSide();
    if (ImGui::IsKeyDown(ImGuiKey_A))
      move = move-cam.getSide();
    if (ImGui::IsKeyDown(ImGuiKey_E))
      move = move+CGE::Vec3f(0, 1, 0);
    if (ImGui::IsKeyDown(ImGuiKey_Q))
      move = move-CGE::Vec3f(0, 1, 0);
    if (move.length() > 0)
      cam.pan(move*speed);
  }

  //Rotation around the point the camera orbits
  arcball_->update(mOrbiting, false, pos);
  cam.orbit(arcball_->getIncTrafo());
}

//! get the string to an attribute
std::string Editor::attribString(int attrib){
  //normal number
  if (attrib < 1000)
    return std::to_string(attrib);
  return vToa_[attrib];
}

//! get the attribute to a string
int Editor::attribValue(const std::string& attrib){
  //try to get a value from string
  int att = aTov_[attrib];
  if (att >= 1000)
    return att;
  else
    return toInt(attrib);
}

//! startup after renderer is initialized
void Editor::startup(){
  Graphic* gfx = Graphic::instance();
  if (!mLoadLevel.empty())
    gfx->openLevel(mLoadLevel);
  if (!mLoadScene.empty()){
    gfx->loadScene(mLoadScene);
    gfx->setFilename(mLoadScene);
  }
  for (unsigned i = 0; i < mLoadModels.size(); ++i){
    if (Graphic::isModelFile(mLoadModels[i])){
      CGE::Vec3f origin;
      if (gfx->addModelFile(mLoadModels[i], &origin))
        gfx->frame(gfx->getCurrNode());
      continue;
    }
    size_t count = gfx->getScene().getMeshes().size();
    gfx->addMesh(mLoadModels[i]);
    if (gfx->getScene().getMeshes().size() > count)
      gfx->addModel(count);
  }
}
