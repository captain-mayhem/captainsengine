#include "physics.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../renderer/level.h"
#include "../renderer/scenenode.h"

namespace CGE{

namespace{

typedef PhysicsBody::Type Type;

//! bit by bit: a node that nobody moved has the very same matrix
bool same(const Matrix& a, const Matrix& b){
  return memcmp(a.getData(), b.getData(), 16*sizeof(float)) == 0;
}

bool isAtOrBelow(const SceneNode* node, const SceneNode* top){
  for (; node; node = node->getParent()){
    if (node == top)
      return true;
  }
  return false;
}

//! a node's place in the space of one above it
Matrix placeBelow(const SceneNode* node, const SceneNode* top){
  Matrix place(Matrix::Identity);
  for (; node && node != top; node = node->getParent())
    place = node->getTrafo()*place;
  return place;
}

void setPlace(SceneNode* node, const Matrix& place){
  node->setTrafo(node->getParent() ? node->getParent()->getWorldTrafo().inverse()*place : place);
}

}

GamePhysics::GamePhysics(){
}

GamePhysics::~GamePhysics(){
}

void GamePhysics::start(Level& level, float gravity){
  stop();
  mLevel = &level;
  mWorld.reset(new PhysicsWorld());
  mWorld->setGravity(Vec3f(0, -gravity, 0));
  for (SceneNode* node : level.getChildren(nullptr))
    collect(node, nullptr);
  for (const std::unique_ptr<Entry>& entry : mEntries)
    build(*entry);
  mWorld->optimize();
}

void GamePhysics::stop(){
  mEvents.clear();
  mById.clear();
  mByNode.clear();
  mEntries.clear();
  mWorld.reset();
  mLevel = nullptr;
}

GamePhysics::Entry* GamePhysics::find(const SceneNode* node){
  auto found = mByNode.find(node);
  return found == mByNode.end() ? nullptr : found->second;
}

const GamePhysics::Entry* GamePhysics::find(const SceneNode* node) const{
  auto found = mByNode.find(node);
  return found == mByNode.end() ? nullptr : found->second;
}

GamePhysics::Entry* GamePhysics::above(const SceneNode* node){
  for (node = node->getParent(); node; node = node->getParent()){
    const Level::NodeInfo* info = mLevel->getInfo(node);
    if (info && info->body.type != Type::None)
      return find(node);
  }
  return nullptr;
}

void GamePhysics::collect(SceneNode* node, Entry* body){
  const Level::NodeInfo* info = mLevel->getInfo(node);
  bool collides = info->collider.shape != Collider::Shape::None;
  Entry* own = body;
  if (info->body.type != Type::None || (collides && !body)){
    mEntries.emplace_back(new Entry());
    own = mEntries.back().get();
    own->node = node;
    own->body = info->body;
    if (own->body.type == Type::None)
      own->body.type = Type::Static;
    mByNode[node] = own;
  }
  if (collides)
    own->colliders.emplace_back(node, placeBelow(node, own->node));
  //a collider that stands by itself takes no others
  if (info->body.type != Type::None)
    body = own;
  for (SceneNode* child : mLevel->getChildren(node))
    collect(child, body);
}

void GamePhysics::build(Entry& entry){
  Vec3f velocity, turning;
  if (entry.id != 0){
    velocity = mWorld->getVelocity(entry.id);
    turning = mWorld->getAngularVelocity(entry.id);
    mWorld->remove(entry.id);
    mById.erase(entry.id);
    entry.id = 0;
  }
  auto warn = [&](const std::string& text){
    if (mWarn)
      mWarn(text);
  };
  entry.place = entry.node->getWorldTrafo();
  std::vector<PhysicsWorld::Shape> shapes;
  std::string error;
  for (const auto& collider : entry.colliders){
    PhysicsWorld::Shape shape;
    shape.collider = mLevel->getInfo(collider.first)->collider;
    shape.place = entry.place*collider.second;
    if (!mLevel->getColliderPoints(collider.first, shape.collider.points, &error))
      warn("the collider of \""+collider.first->getName()+"\" is left out: "+error);
    else
      shapes.push_back(std::move(shape));
  }
  if (shapes.empty()){
    if (entry.colliders.empty())
      warn("the body \""+entry.node->getName()+"\" has no collider: nothing collides with it");
    return;
  }
  entry.id = mWorld->add(entry.body, shapes, entry.place, &error);
  if (entry.id == 0){
    warn("the body \""+entry.node->getName()+"\" is left out: "+error);
    return;
  }
  mById[entry.id] = &entry;
  entry.rest = mWorld->getPlace(entry.id).inverse()*entry.place;
  mWorld->setVelocity(entry.id, velocity);
  mWorld->setAngularVelocity(entry.id, turning);
}

void GamePhysics::add(SceneNode* node){
  if (!mWorld || !mLevel->isLevelNode(node))
    return;
  Entry* body = above(node);
  size_t colliders = body ? body->colliders.size() : 0;
  size_t first = mEntries.size();
  collect(node, body);
  for (size_t i = first; i < mEntries.size(); ++i)
    build(*mEntries[i]);
  if (body && body->colliders.size() > colliders)
    build(*body);
}

void GamePhysics::remove(SceneNode* node){
  if (!mWorld)
    return;
  Entry* body = above(node);
  for (size_t i = mEntries.size(); i-- > 0;){
    Entry& entry = *mEntries[i];
    if (!isAtOrBelow(entry.node, node))
      continue;
    for (const std::unique_ptr<Entry>& area : mEntries)
      area->inside.erase(std::remove(area->inside.begin(), area->inside.end(), entry.node), area->inside.end());
    if (entry.id != 0){
      mWorld->remove(entry.id);
      mById.erase(entry.id);
    }
    mByNode.erase(entry.node);
    mEntries.erase(mEntries.begin()+i);
  }
  if (!body)
    return;
  size_t colliders = body->colliders.size();
  body->colliders.erase(std::remove_if(body->colliders.begin(), body->colliders.end(), [&](const std::pair<SceneNode*, Matrix>& collider){
    return isAtOrBelow(collider.first, node);
  }), body->colliders.end());
  if (body->colliders.size() != colliders)
    build(*body);
}

//! the body follows its node; false if nothing changed
bool GamePhysics::follow(Entry& entry){
  bool changed = false;
  for (auto& collider : entry.colliders){
    if (collider.first == entry.node)
      continue;
    Matrix place = placeBelow(collider.first, entry.node);
    if (!same(place, collider.second)){
      collider.second = place;
      changed = true;
    }
  }
  Matrix place = entry.node->getWorldTrafo();
  if (!changed && same(place, entry.place))
    return false;
  if (entry.id == 0){
    entry.place = place;
    return true;
  }
  //another size needs other shapes
  for (int axis = 0; axis < 3 && !changed; ++axis){
    auto length = [&](const Matrix& m){
      return Vec3f(m.at(4*axis), m.at(4*axis+1), m.at(4*axis+2)).length();
    };
    float before = length(entry.place);
    changed = fabsf(length(place)-before) > 1e-3f*before;
  }
  if (changed){
    build(entry);
    return true;
  }
  entry.place = place;
  if (entry.body.type == Type::Kinematic && !entry.fresh)
    mWorld->moveTo(entry.id, place*entry.rest.inverse());
  else
    mWorld->setPlace(entry.id, place*entry.rest.inverse());
  return true;
}

void GamePhysics::update(){
  for (const std::unique_ptr<Entry>& entry : mEntries)
    follow(*entry);
}

void GamePhysics::step(double dt){
  if (!mWorld)
    return;
  update();
  mWorld->step(dt);
  for (const std::unique_ptr<Entry>& entry : mEntries){
    entry->fresh = false;
    if (entry->body.type != Type::Rigid || entry->id == 0 || mWorld->isSleeping(entry->id))
      continue;
    setPlace(entry->node, mWorld->getPlace(entry->id)*entry->rest);
    entry->place = entry->node->getWorldTrafo();
  }
  updateAreas();
}

void GamePhysics::updateAreas(){
  mEvents.clear();
  for (const std::unique_ptr<Entry>& entry : mEntries){
    if (entry->body.type != Type::Area)
      continue;
    std::vector<SceneNode*> inside;
    for (PhysicsWorld::BodyId id : mWorld->getOverlaps(entry->id)){
      if (SceneNode* node = getNode(id))
        inside.push_back(node);
    }
    auto has = [](const std::vector<SceneNode*>& list, SceneNode* node){
      return std::find(list.begin(), list.end(), node) != list.end();
    };
    for (SceneNode* node : entry->inside){
      if (!has(inside, node))
        mEvents.push_back({entry->node, node, false});
    }
    for (SceneNode* node : inside){
      if (!has(entry->inside, node))
        mEvents.push_back({entry->node, node, true});
    }
    entry->inside.swap(inside);
  }
}

PhysicsBody::Type GamePhysics::getType(const SceneNode* node) const{
  const Entry* entry = find(node);
  return entry ? entry->body.type : Type::None;
}

Vec3f GamePhysics::getGravity() const{
  return mWorld ? mWorld->getGravity() : Vec3f();
}

Vec3f GamePhysics::getVelocity(const SceneNode* node) const{
  const Entry* entry = find(node);
  if (!entry)
    return Vec3f();
  return entry->body.type == Type::Character ? entry->velocity : mWorld->getVelocity(entry->id);
}

void GamePhysics::setVelocity(const SceneNode* node, const Vec3f& velocity){
  Entry* entry = find(node);
  if (!entry)
    return;
  if (entry->body.type == Type::Character)
    entry->velocity = velocity;
  else
    mWorld->setVelocity(entry->id, velocity);
}

Vec3f GamePhysics::getAngularVelocity(const SceneNode* node) const{
  const Entry* entry = find(node);
  return entry ? mWorld->getAngularVelocity(entry->id) : Vec3f();
}

void GamePhysics::setAngularVelocity(const SceneNode* node, const Vec3f& velocity){
  if (const Entry* entry = find(node))
    mWorld->setAngularVelocity(entry->id, velocity);
}

void GamePhysics::applyImpulse(const SceneNode* node, const Vec3f& impulse, const Vec3f* offset){
  const Entry* entry = find(node);
  if (entry && offset)
    mWorld->applyImpulse(entry->id, impulse, *offset);
  else if (entry)
    mWorld->applyImpulse(entry->id, impulse);
}

void GamePhysics::applyForce(const SceneNode* node, const Vec3f& force, const Vec3f* offset){
  const Entry* entry = find(node);
  if (entry && offset)
    mWorld->applyForce(entry->id, force, *offset);
  else if (entry)
    mWorld->applyForce(entry->id, force);
}

const PhysicsWorld::Motion& GamePhysics::moveAndSlide(SceneNode* node, double dt){
  static const PhysicsWorld::Motion none;
  Entry* entry = find(node);
  if (!entry || entry->body.type != Type::Character)
    return none;
  //the script may have turned or moved it before
  follow(*entry);
  Matrix place = entry->place;
  Vec3f to;
  const PhysicsWorld::Motion* motion = &none;
  if (entry->id == 0){
    //nothing to collide with: it just moves
    Vec3f way = entry->velocity*(float)dt;
    to = Vec3f(place.at(12)+way.x, place.at(13)+way.y, place.at(14)+way.z);
  }
  else{
    motion = &mWorld->moveAndSlide(entry->id, entry->velocity, dt);
    to = mWorld->getPlace(entry->id).getTranslation();
  }
  //only its place: its turn and its size stay as they are, to the last bit
  if (node->getParent())
    to = node->getParent()->getWorldTrafo().inverse()*to;
  Matrix local = node->getTrafo();
  local.at(12) = to.x;
  local.at(13) = to.y;
  local.at(14) = to.z;
  node->setTrafo(local);
  entry->place = node->getWorldTrafo();
  return *motion;
}

const PhysicsWorld::Motion& GamePhysics::getMotion(const SceneNode* node) const{
  static const PhysicsWorld::Motion none;
  const Entry* entry = find(node);
  return entry ? mWorld->getMotion(entry->id) : none;
}

std::vector<SceneNode*> GamePhysics::getOverlaps(const SceneNode* area) const{
  const Entry* entry = find(area);
  return entry ? entry->inside : std::vector<SceneNode*>();
}

bool GamePhysics::castRay(const Vec3f& from, const Vec3f& to, RayHit& hit, unsigned mask, const std::vector<const SceneNode*>& exclude) const{
  if (!mWorld)
    return false;
  std::vector<PhysicsWorld::BodyId> ids;
  for (const SceneNode* node : exclude){
    if (const Entry* entry = find(node))
      ids.push_back(entry->id);
  }
  PhysicsWorld::RayHit found;
  if (!mWorld->castRay(from, to, found, mask, ids))
    return false;
  hit.node = getNode(found.body);
  hit.position = found.position;
  hit.normal = found.normal;
  return hit.node != nullptr;
}

SceneNode* GamePhysics::getNode(PhysicsWorld::BodyId id) const{
  auto found = mById.find(id);
  return found == mById.end() ? nullptr : found->second->node;
}

}
