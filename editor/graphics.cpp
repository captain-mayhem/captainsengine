#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>

#include "system/engine.h"
#include "io/json.h"
#include "mesh/animation.h"
#include "mesh/mesh.h"
#include "mesh/model.h"
#include "mesh/modelfile.h"
#include "renderer/light.h"
#include "platform/assets.h"
#include "renderer/drawcontext.h"
#include "renderer/renderdevice.h"
#include "renderer/textureloader.h"
#include "math/matrixstack.h"
#include "renderpass/Forward.h"
#include "renderpass/LightPrepass.h"

#include "editor.h"
#include "menu.h"
#include "graphics.h"

using CGE::Engine;
using CGE::Mesh;
using CGE::Model;
using namespace CGE;

TR_CHANNEL(CGE_Editor);

Graphic* Graphic::gra_ = NULL;

namespace{

std::string extensionOf(const std::string& filename){
  size_t dot = filename.find_last_of('.');
  if (dot == std::string::npos)
    return "";
  std::string ext = filename.substr(dot+1);
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c){return (char)std::tolower(c);});
  return ext;
}

//! widens box by the meshes' boxes at and below node, in trafo
void addBounds(const SceneNode* node, const Matrix& parent, Vec3f& lower, Vec3f& upper){
  Matrix trafo = parent*node->getTrafo();
  if (node->getType() == SceneNode::MESH && ((const Model*)node)->getMesh()){
    //a skinned mesh in its pose
    BBox box = ((const Model*)node)->getExtents();
    Vec3f lo = box.getMin();
    Vec3f hi = box.getMax();
    for (int i = 0; i < 8; ++i){
      Vec3f corner(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z);
      Vec3f p = trafo*corner;
      lower = Vec3f((std::min)(lower.x, p.x), (std::min)(lower.y, p.y), (std::min)(lower.z, p.z));
      upper = Vec3f((std::max)(upper.x, p.x), (std::max)(upper.y, p.y), (std::max)(upper.z, p.z));
    }
  }
  for (const SceneNode* child : node->getChildren())
    addBounds(child, trafo, lower, upper);
}

}

Graphic::Graphic() : mHistoryPos(-1), mSavedPos(-1){
  currNode_ = NULL;
  mDefaultLights = true;
  filename_ = "";

  mLevel.getScene().setActiveCam(&mCam);
  //the ground from above, at an angle
  mCam.moveForward(-5);
  mCam.orbit(Matrix(Matrix::Rotation, Vec3f(0, 1, 0), 0.6f));
  mCam.orbit(Matrix(Matrix::Rotation, Vec3f(1, 0, 0), 0.5f));
#ifndef RENDER_EMBEDDED
  mTechnique = new CGE::ForwardRenderer();
#else
  mTechnique = new CGE::LightPrepassRenderer();
#endif
  mTechnique->createResources(*Engine::instance()->getDrawContext());
  mTechnique->setScene(mLevel.getScene());
  //the empty level is the first state
  commit();
  mSavedPos = mHistoryPos;
}

Graphic::~Graphic(){
  Menu::release();
  mPlayers.clear();
  mTechnique->releaseResources(*Engine::instance()->getDrawContext());
  delete mTechnique;
}

void Graphic::init(){
  gra_ = new Graphic();
  CGE::VirtualScreen& screen = Engine::instance()->getVirtualScreen();
  gra_->resize_(screen.getWindowWidth(), screen.getWindowHeight());

  Editor::instance()->startup();
}

void Graphic::render(){
  Editor::instance()->update();
  float dt = (float)Engine::instance()->getFrameInterval();
  for (auto& entry : gra_->mPlayers)
    entry.second->update(dt);
  //the lights follow their nodes
  gra_->mLevel.updateLights();
  gra_->render_();
  Menu::render();
}

void Graphic::resize(int width, int height){
  gra_->resize_(width, height);
}

void Graphic::resize_(int width, int height){
  //the view keeps the window's shape
  if (width <= 0 || height <= 0)
    return;
  const Frustum& frustum = mCam.getFrustum();
  mCam.project(frustum.getAngle(), (float)width/(float)height, frustum.getNearDist(), frustum.getFarDist());
}

void Graphic::render_(){
  Gfx::DrawContext& ctx = *Engine::instance()->getDrawContext();
  //a scene without lights would be drawn unlit: a key and a fill light
  //from the camera's side, turning with it
  std::vector<Light*>& lights = getScene().getLights();
  bool defaultLights = mDefaultLights && lights.empty();
  Light key(Light::Directional, Vec3f());
  Light fill(Light::Directional, Vec3f());
  if (defaultLights){
    Matrix inv = mCam.getViewMat().inverse();
    Vec3f side = inv*Vec4f(1, 0, 0, 0);
    Vec3f up = inv*Vec4f(0, 1, 0, 0);
    Vec3f back = inv*Vec4f(0, 0, 1, 0);
    Vec3f keyDir = side*0.5f+up*0.8f+back;
    Vec3f fillDir = side*-0.8f+up*0.1f+back*0.6f;
    key.setPosition(Vec4f(keyDir.x, keyDir.y, keyDir.z, 0));
    fill.setPosition(Vec4f(fillDir.x, fillDir.y, fillDir.z, 0));
    fill.setColor(Color(0.45f, 0.45f, 0.5f, 1));
    lights.push_back(&key);
    lights.push_back(&fill);
  }
  //the scene with its camera and lights, straight into the window
  Gfx::PassDesc pass;
  pass.clearColor = {0.5f, 0.5f, 0.5f, 1.0f};
  ctx.setColor(1.0,1.0,1.0,1.0);
  ctx.setTexture(nullptr);
  ctx.setBlend(Gfx::BlendMode::Opaque);
  ctx.setCull(Gfx::CullMode::Back);
  mTechnique->render(ctx, pass);
  if (Editor::instance()->getShowGrid())
    drawGrid(ctx);
  ctx.setCull(Gfx::CullMode::Off);
  ctx.setDepth(false, false);
  if (defaultLights){
    lights.erase(std::remove(lights.begin(), lights.end(), &key), lights.end());
    lights.erase(std::remove(lights.begin(), lights.end(), &fill), lights.end());
  }
}

void Graphic::drawGrid(Gfx::DrawContext& ctx){
  //the grid's lines over the scene, hidden behind its models
  Gfx::PassDesc pass;
  pass.colorLoad = Gfx::LoadAction::Load;
  pass.depthLoad = Gfx::LoadAction::Load;
  Gfx::RenderDevice& device = ctx.getDevice();
  if (!device.beginPass(pass))
    return;
  mCam.activate(ctx);
  struct GridVertex{
    float x, y, z;
    unsigned char color[4];
  };
  static const Gfx::VertexLayout layout = {
    {
      {Gfx::ATTR_POSITION, Gfx::VertexFormat::Float3, 0, 0},
      {Gfx::ATTR_COLOR, Gfx::VertexFormat::UByte4Norm, 0, 12},
    },
    {{(int)sizeof(GridVertex), false}},
  };
  float step = Editor::instance()->getGridStep();
  if (step <= 0)
    step = 1;
  //enough cells to reach well beyond the point orbited; a major line every ten
  const int cells = 60;
  Vec3f pivot = mCam.getPosition()+mCam.getForward()*mCam.getOrbitDistance();
  float major = step*10;
  float cx = floorf(pivot.x/major+0.5f)*major;
  float cz = floorf(pivot.z/major+0.5f)*major;
  std::vector<GridVertex> vertices;
  vertices.reserve((cells*2+1)*4);
  auto add = [&](float x0, float z0, float x1, float z1, const unsigned char* color){
    GridVertex a = {x0, 0, z0, {color[0], color[1], color[2], color[3]}};
    GridVertex b = {x1, 0, z1, {color[0], color[1], color[2], color[3]}};
    vertices.push_back(a);
    vertices.push_back(b);
  };
  const unsigned char minorColor[4] = {150, 150, 150, 255};
  const unsigned char majorColor[4] = {205, 205, 205, 255};
  const unsigned char xAxis[4] = {220, 70, 70, 255};
  const unsigned char zAxis[4] = {70, 110, 230, 255};
  float extent = cells*step;
  for (int i = -cells; i <= cells; ++i){
    float x = cx+i*step;
    float z = cz+i*step;
    bool majorX = fabsf(remainderf(x, major)) < step*0.5f;
    bool majorZ = fabsf(remainderf(z, major)) < step*0.5f;
    add(x, cz-extent, x, cz+extent, fabsf(x) < step*0.5f ? zAxis : majorX ? majorColor : minorColor);
    add(cx-extent, z, cx+extent, z, fabsf(z) < step*0.5f ? xAxis : majorZ ? majorColor : minorColor);
  }
  std::unique_ptr<Gfx::Buffer> buffer = device.createBuffer({Gfx::BufferType::Vertex, Gfx::Usage::Immutable,
    vertices.size()*sizeof(GridVertex)}, vertices.data());
  ctx.model().push();
  ctx.model().loadIdentity();
  ctx.setColor(1, 1, 1, 1);
  ctx.setTexture(nullptr);
  ctx.setBlend(Gfx::BlendMode::Opaque);
  ctx.setCull(Gfx::CullMode::Off);
  ctx.setDepth(true, false);
  ctx.draw(Gfx::BuiltinShader::Color, buffer.get(), layout, Gfx::PrimitiveType::Lines, (int)vertices.size());
  ctx.model().pop();
  device.endPass();
}

// --- files ---

bool Graphic::isModelFile(const std::string& filename){
  std::string ext = extensionOf(filename);
  return ext == "gltf" || ext == "glb" || ext == "obj";
}

bool Graphic::isImageFile(const std::string& filename){
  std::string ext = extensionOf(filename);
  return ext == "png" || ext == "jpg" || ext == "jpeg" || ext == "bmp" || ext == "gif" || ext == "tif" || ext == "tiff";
}

bool Graphic::isLevelFile(const std::string& filename){
  return extensionOf(filename) == "json";
}

bool Graphic::isTypesFile(const std::string& filename){
  if (!isLevelFile(filename))
    return false;
  std::string text;
  JsonValue json;
  return Assets::loadText(filename, text) && JsonValue::parse(text, json) && ObjectTypes::isTypesJson(json);
}

void Graphic::newLevel(){
  mPlayers.clear();
  if (currNode_ && mLevel.isLevelNode(currNode_))
    currNode_ = nullptr;
  //the next level of the game has the same object types
  std::string types = mLevel.getTypesFile();
  mLevel.clear();
  mLevel.setTypesFile(types);
  mLevelFile.clear();
  mHistory.clear();
  mHistoryPos = -1;
  syncTypes();
  commit();
  mSavedPos = mHistoryPos;
}

bool Graphic::openLevel(const std::string& filename){
  mPlayers.clear();
  if (currNode_ && mLevel.isLevelNode(currNode_))
    currNode_ = nullptr;
  std::string error;
  if (!mLevel.load(filename, &error)){
    mMessage = "Cannot open "+filename+": "+error;
    //what was there is gone; an empty level then
    mLevel.clear();
    mLevelFile.clear();
    mHistory.clear();
    mHistoryPos = -1;
    syncTypes();
    commit();
    mSavedPos = mHistoryPos;
    return false;
  }
  mMessage.clear();
  if (!mLevel.getWarnings().empty()){
    mMessage = std::to_string(mLevel.getWarnings().size())+" warnings for "+filename+":";
    for (const std::string& warning : mLevel.getWarnings())
      mMessage += "\n"+warning;
  }
  mLevelFile = filename;
  syncTypes();
  mHistory.clear();
  mHistoryPos = -1;
  commit();
  mSavedPos = mHistoryPos;
  return true;
}

bool Graphic::saveLevel(const std::string& filename){
  std::string file = filename.empty() ? mLevelFile : filename;
  if (file.empty())
    return false;
  std::string error;
  if (!mLevel.save(file, &error)){
    mMessage = error;
    return false;
  }
  mLevelFile = file;
  mSavedPos = mHistoryPos;
  if (!getOtherNodes().empty())
    mMessage = "Saved "+file+"; the old scene's models aren't part of the level (save them with Old scene, Save)";
  else
    mMessage = "Saved "+file;
  return true;
}

// --- making ---

Vec3f Graphic::placeInFront() const{
  CGE::VirtualScreen& screen = Engine::instance()->getVirtualScreen();
  Vec3f point;
  float w = (float)screen.getWindowWidth();
  float h = (float)screen.getWindowHeight();
  //where the view's centre meets the ground, if near enough; else the point the camera orbits
  if (!groundPoint(w*0.5f, h*0.5f, 0, point) || (point-mCam.getPosition()).length() > mCam.getOrbitDistance()*3)
    point = mCam.getPosition()+mCam.getForward()*mCam.getOrbitDistance();
  return Editor::instance()->snapPoint(point);
}

CGE::SceneNode* Graphic::addModelFile(const std::string& filename, const Vec3f* at, bool keep){
  TR_USE(CGE_Editor);
  std::string error;
  SceneNode* node = mLevel.addModel(filename, nullptr, &error);
  if (!node){
    TR_ERROR("%s", error.c_str());
    mMessage = error;
    return nullptr;
  }
  //the textures are made now, not at the first draw
  if (ModelFile* model = mLevel.getModelFile(node)){
    model->buildBuffers(*Engine::instance()->getRenderDevice());
    if (!model->getWarnings().empty())
      mMessage = std::to_string(model->getWarnings().size())+" warnings for "+filename+" (see the Inspector)";
  }
  node->setTrafo(Matrix(Matrix::Translation, at ? *at : placeInFront()));
  currNode_ = node;
  //a model too large for the view (e.g. made in centimetres) is shown whole
  Vec3f lower, upper;
  if (getBounds(node, lower, upper) && (upper-lower).length() > mCam.getOrbitDistance())
    frame(node);
  if (keep)
    commit();
  return node;
}

CGE::SceneNode* Graphic::addEmpty(bool child){
  SceneNode* parent = child && mLevel.isLevelNode(currNode_) ? currNode_ : nullptr;
  SceneNode* node = mLevel.addEmpty("Empty", parent);
  if (!parent)
    node->setTrafo(Matrix(Matrix::Translation, placeInFront()));
  currNode_ = node;
  commit();
  return node;
}

CGE::SceneNode* Graphic::addLight(CGE::Light::Type type){
  SceneNode* node = mLevel.addLight(type);
  Vec3f at = placeInFront();
  if (type == Light::Directional){
    //shining down from the side
    NodePose pose;
    pose.translation = at+Vec3f(0, 5, 0);
    pose.rotation = Quaternion::fromAxisAngle(0, 1, 0, 0.6f)*Quaternion::fromAxisAngle(1, 0, 0, -0.9f);
    node->setTrafo(pose.toMatrix());
  }
  else if (type == Light::Spot){
    //above, shining down
    NodePose pose;
    pose.translation = at+Vec3f(0, 4, 0);
    pose.rotation = Quaternion::fromAxisAngle(1, 0, 0, -1.5707963f);
    node->setTrafo(pose.toMatrix());
  }
  else
    node->setTrafo(Matrix(Matrix::Translation, at+Vec3f(0, 2, 0)));
  currNode_ = node;
  mLevel.updateLights();
  commit();
  return node;
}

CGE::SceneNode* Graphic::addCamera(){
  SceneNode* node = mLevel.addCamera();
  cameraFromView(node);
  currNode_ = node;
  commit();
  return node;
}

CGE::SceneNode* Graphic::addObject(const std::string& typeName, const Vec3f* at){
  const ObjectType* type = mTypes.find(typeName);
  if (!type)
    return nullptr;
  SceneNode* node = nullptr;
  if (!type->model.empty()){
    node = addModelFile(type->model, at, false);
    if (!node)
      return nullptr;
  }
  else{
    node = mLevel.addEmpty(type->name);
    node->setTrafo(Matrix(Matrix::Translation, at ? *at : placeInFront()));
  }
  //named after the type, as the plain node is
  node->setName(type->name);
  mTypes.apply(mLevel, node, type->name);
  currNode_ = node;
  commit();
  return node;
}

// --- object types ---

bool Graphic::setTypesFile(const std::string& file){
  mLevel.setTypesFile(file);
  bool read = reloadTypes();
  commit();
  return read;
}

bool Graphic::reloadTypes(){
  mTypesRead.clear();
  mTypesRead.push_back('\0');
  return syncTypes();
}

bool Graphic::syncTypes(){
  const std::string& file = mLevel.getTypesFile();
  if (file == mTypesRead)
    return true;
  mTypesRead = file;
  mTypes.clear();
  if (file.empty())
    return true;
  std::string error;
  //after what the level's opening said
  std::string said = mMessage.empty() ? "" : mMessage+"\n";
  if (!mTypes.load(file, &error)){
    mMessage = said+"Cannot read the object types: "+error;
    return false;
  }
  if (!mTypes.getWarnings().empty()){
    mMessage = said+std::to_string(mTypes.getWarnings().size())+" warnings for "+file+":";
    for (const std::string& warning : mTypes.getWarnings())
      mMessage += "\n"+warning;
  }
  return true;
}

void Graphic::duplicateSelection(){
  if (!currNode_)
    return;
  if (!mLevel.isLevelNode(currNode_)){
    copyNode(currNode_);
    return;
  }
  SceneNode* copy = mLevel.duplicate(currNode_);
  if (!copy)
    return;
  currNode_ = copy;
  commit();
}

void Graphic::deleteSelection(){
  if (!currNode_)
    return;
  if (!mLevel.isLevelNode(currNode_)){
    deleteNode(currNode_);
    return;
  }
  //the players of the copies below it go with them
  for (auto it = mPlayers.begin(); it != mPlayers.end();){
    bool below = false;
    for (SceneNode* n = it->first; n; n = n->getParent())
      below = below || n == currNode_;
    it = below ? mPlayers.erase(it) : std::next(it);
  }
  mLevel.remove(currNode_);
  currNode_ = nullptr;
  commit();
}

// --- history ---

Graphic::Snapshot Graphic::snapshot() const{
  Snapshot snap;
  snap.level = mLevel.toJson().write(0);
  //the way to the selection
  std::vector<int> path;
  for (SceneNode* node = mLevel.isLevelNode(currNode_) ? currNode_ : nullptr; node; node = node->getParent()){
    std::vector<SceneNode*> siblings = mLevel.getChildren(node->getParent());
    auto found = std::find(siblings.begin(), siblings.end(), node);
    path.insert(path.begin(), (int)(found-siblings.begin()));
  }
  snap.selection = path;
  return snap;
}

void Graphic::restore(const Snapshot& snap){
  mPlayers.clear();
  bool otherSelected = currNode_ && !mLevel.isLevelNode(currNode_);
  JsonValue json;
  JsonValue::parse(snap.level, json);
  mLevel.fromJson(json);
  if (!otherSelected){
    currNode_ = nullptr;
    SceneNode* node = nullptr;
    for (int index : snap.selection){
      std::vector<SceneNode*> children = mLevel.getChildren(node);
      if (index < 0 || index >= (int)children.size()){
        node = nullptr;
        break;
      }
      node = children[index];
    }
    currNode_ = node;
  }
  mLevel.updateLights();
  syncTypes();
}

void Graphic::commit(){
  //what was undone is gone
  if (mHistoryPos+1 < (int)mHistory.size())
    mHistory.resize(mHistoryPos+1);
  if (mSavedPos > mHistoryPos)
    mSavedPos = -1;
  Snapshot snap = snapshot();
  //a change that changed nothing (e.g. a drag back to where it began) only keeps the selection
  if (mHistoryPos >= 0 && mHistory[mHistoryPos].level == snap.level){
    mHistory[mHistoryPos].selection = snap.selection;
    return;
  }
  mHistory.push_back(snap);
  //at most 200 steps back
  if (mHistory.size() > 200){
    mHistory.erase(mHistory.begin());
    if (mSavedPos >= 0)
      --mSavedPos;
  }
  mHistoryPos = (int)mHistory.size()-1;
}

void Graphic::undo(){
  if (!canUndo())
    return;
  //the selection now goes back with it
  mHistory[mHistoryPos].selection = snapshot().selection;
  --mHistoryPos;
  restore(mHistory[mHistoryPos]);
}

void Graphic::redo(){
  if (!canRedo())
    return;
  ++mHistoryPos;
  restore(mHistory[mHistoryPos]);
}

// --- the selection ---

CGE::Model* Graphic::getCurrModel() const{
  if (!currNode_ || currNode_->getType() != SceneNode::MESH || mLevel.isLevelNode(currNode_))
    return nullptr;
  return (Model*)currNode_;
}

CGE::ModelFile* Graphic::getModelFileOf(CGE::SceneNode* node) const{
  return mLevel.getModelFile(node);
}

CGE::AnimationPlayer* Graphic::getPlayer(CGE::SceneNode* node){
  if (!getModelFileOf(node))
    return nullptr;
  std::unique_ptr<AnimationPlayer>& player = mPlayers[node];
  if (!player)
    player.reset(new AnimationPlayer(node));
  return player.get();
}

bool Graphic::getBounds(CGE::SceneNode* node, Vec3f& lower, Vec3f& upper) const{
  if (!node)
    return false;
  lower = Vec3f(FLT_MAX, FLT_MAX, FLT_MAX);
  upper = Vec3f(-FLT_MAX, -FLT_MAX, -FLT_MAX);
  SceneNode* parent = node->getParent();
  addBounds(node, parent ? parent->getWorldTrafo() : Matrix(Matrix::Identity), lower, upper);
  return lower.x <= upper.x;
}

void Graphic::frame(CGE::SceneNode* node){
  if (!node)
    return;
  Vec3f lower, upper;
  if (!getBounds(node, lower, upper)){
    //a plain node or a light: its place, from a few units away
    Vec3f at = node->getWorldTrafo().getTranslation();
    lower = at-Vec3f(1, 1, 1);
    upper = at+Vec3f(1, 1, 1);
  }
  Vec3f center = (lower+upper)*0.5f;
  float radius = (upper-lower).length()*0.5f;
  if (radius < 0.001f)
    radius = 0.001f;
  //the bounding sphere fits the narrower side of the view
  const Frustum& frustum = mCam.getFrustum();
  float half = frustum.getAngle()*0.5f*3.14159265f/180.0f;
  if (frustum.getRatio() < 1.0f)
    half = atanf(tanf(half)*frustum.getRatio());
  mCam.lookAtFrom(center, radius/sinf(half)*1.1f);
}

void Graphic::lookThrough(CGE::SceneNode* node){
  Camera camera;
  const Frustum& frustum = mCam.getFrustum();
  if (!mLevel.applyCamera(node, camera, frustum.getRatio()))
    return;
  if (!mSavedView.saved){
    mSavedView.saved = true;
    mSavedView.trafo = mCam.getViewMat();
    mSavedView.fov = frustum.getAngle();
    mSavedView.nearDist = frustum.getNearDist();
    mSavedView.farDist = frustum.getFarDist();
    mSavedView.orbitDistance = mCam.getOrbitDistance();
  }
  const Frustum& seen = camera.getFrustum();
  mCam.project(seen.getAngle(), frustum.getRatio(), seen.getNearDist(), seen.getFarDist());
  mCam.setCamTrafo(camera.getViewMatrix());
}

void Graphic::cameraFromView(CGE::SceneNode* node){
  Level::NodeInfo* info = mLevel.getInfo(node);
  if (!info || info->kind != Level::NodeKind::Camera)
    return;
  //the view's place and turn, without a scale
  Matrix world = mCam.getViewMat().inverse();
  SceneNode* parent = node->getParent();
  Matrix parentWorld = parent ? parent->getWorldTrafo() : Matrix(Matrix::Identity);
  node->setTrafo(parentWorld.inverse()*world);
  info->camera.fov = mCam.getFrustum().getAngle();
}

void Graphic::restoreView(){
  if (!mSavedView.saved)
    return;
  mSavedView.saved = false;
  mCam.project(mSavedView.fov, mCam.getFrustum().getRatio(), mSavedView.nearDist, mSavedView.farDist);
  mCam.setCamTrafo(mSavedView.trafo);
  mCam.setOrbitDistance(mSavedView.orbitDistance);
}

// --- the view ---

CGE::Matrix Graphic::getProjection() const{
  const CGE::Frustum& frustum = mCam.getFrustum();
  float top = frustum.getNearDist()*tanf(frustum.getAngle()*3.14159265f/360.0f);
  float right = top*frustum.getRatio();
  return Matrix(Matrix::Perspective, -right, right, -top, top, frustum.getNearDist(), frustum.getFarDist());
}

CGE::Ray Graphic::pickingRay(float x, float y) const{
  CGE::VirtualScreen& screen = CGE::Engine::instance()->getVirtualScreen();
  Matrix proj = getProjection();
  Ray r;
  r.buildPickingRay(x, y, (float)screen.getWindowWidth(), (float)screen.getWindowHeight(), proj.getData()[0], proj.getData()[5], proj.getData()[10]);
  Matrix view = const_cast<EditCam&>(mCam).getViewMat();
  r.transform(view.inverse());
  return r;
}

bool Graphic::groundPoint(float x, float y, float height, Vec3f& point) const{
  Ray r = pickingRay(x, y);
  Vec3f dir = r.getDirection();
  if (std::fabs(dir.y) < 1e-6f)
    return false;
  float t = (height-r.getOrigin().y)/dir.y;
  if (t < 0)
    return false;
  point = r.getOrigin()+dir*t;
  return true;
}

bool Graphic::toScreen(const Vec3f& point, float& x, float& y) const{
  Matrix view = const_cast<EditCam&>(mCam).getViewMat();
  Vec4f clip = getProjection()*(view*Vec4f(point.x, point.y, point.z, 1));
  if (clip.w <= 1e-6f)
    return false;
  CGE::VirtualScreen& screen = CGE::Engine::instance()->getVirtualScreen();
  x = (clip.x/clip.w*0.5f+0.5f)*(float)screen.getWindowWidth();
  y = (0.5f-clip.y/clip.w*0.5f)*(float)screen.getWindowHeight();
  return true;
}

// --- old scene files ---

void Graphic::addMesh(std::string filename){
  TR_USE(CGE_Editor);
  CGE::Mesh* mesh = new CGE::Mesh();
  if (!mesh->loadFromFile(filename)){
    TR_ERROR("cannot load file %s", filename.c_str());
    mMessage = "Cannot load "+filename;
    delete mesh;
    return;
  }
  mesh->buildBuffers(*Engine::instance()->getRenderDevice());
  getScene().addMesh(mesh);
}

void Graphic::addModel(unsigned int idx){
  Mesh* mesh = getScene().getMeshes()[idx];
  Model* mdl = new Model(mesh);
  float offset = Editor::instance()->getGridOffset();
  Matrix mat = Matrix(Matrix::Translation, Vector3D(offset,0,offset));
  mdl->setTrafo(mat);
  currNode_ = mdl;
  getScene().addModel(mdl);
}

void Graphic::addTexture(const std::string& filename){
  getScene().addDeviceTexture(Gfx::loadTexture(*Engine::instance()->getRenderDevice(), filename), filename);
}

void Graphic::loadScene(const std::string& filename){
  getScene().load(filename, *Engine::instance()->getRenderDevice());
}

std::vector<CGE::SceneNode*> Graphic::getOtherNodes() const{
  std::vector<SceneNode*> nodes;
  for (SceneNode* node : const_cast<Level&>(mLevel).getScene().getNodes()){
    if (!mLevel.isLevelNode(node))
      nodes.push_back(node);
  }
  return nodes;
}

void Graphic::copyNode(CGE::SceneNode* node){
  if (!node || mLevel.isLevelNode(node))
    return;
  SceneNode* copy = node->clone();
  copy->setName(node->getName());
  getScene().addNode(copy);
  currNode_ = copy;
}

void Graphic::deleteNode(CGE::SceneNode* node){
  if (!node || mLevel.isLevelNode(node))
    return;
  getScene().removeNode(node);
  if (currNode_ == node)
    currNode_ = nullptr;
  delete node;
}
