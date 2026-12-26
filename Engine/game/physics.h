#ifndef CGE_GAME_PHYSICS_H
#define CGE_GAME_PHYSICS_H

#include <cge_export.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../math/matrix.h"
#include "../physics/physicsworld.h"

namespace CGE{

class Level;
class SceneNode;

//! The physics of a running game: the bodies and colliders of a level's nodes (Level::NodeInfo) in a PhysicsWorld
/*! The nodes and their bodies follow each other in every step: a rigid
    body moves its node, and a node that was moved takes its body along. A
    kinematic body is moved through the world and pushes what is in its
    way, the others are put there. A body gets the colliders at its node and
    below it, down to the next body; a collider without a body is a static
    body of its own.

    The functions that take a node do nothing (or return nothing) if it
    isn't such a body. */
class CGE_API GamePhysics{
public:
  //! a body came into an area, or left it
  struct AreaEvent{
    SceneNode* area;
    SceneNode* body;
    bool entered;
  };
  struct RayHit{
    //! the body's node
    SceneNode* node = nullptr;
    Vec3f position;
    Vec3f normal;
  };

  GamePhysics();
  ~GamePhysics();
  GamePhysics(const GamePhysics&) = delete;
  GamePhysics& operator=(const GamePhysics&) = delete;

  //! told what is wrong with a level's bodies, e.g. one without a collider
  void setWarnings(const std::function<void(const std::string&)>& warn) {mWarn = warn;}

  //! makes the bodies of a level, which stays until stop
  void start(Level& level, float gravity);
  void stop();
  //! after a node was added to the level, with what is below it
  void add(SceneNode* node);
  //! before a node goes, with what is below it
  void remove(SceneNode* node);

  //! the bodies follow the nodes that were moved
  void update();
  //! the world goes on by dt seconds, and the rigid bodies' nodes with it
  void step(double dt);
  //! what the areas saw in the last step
  const std::vector<AreaEvent>& getAreaEvents() const {return mEvents;}

  //! what a node is; None without a body
  PhysicsBody::Type getType(const SceneNode* node) const;
  Vec3f getGravity() const;

  //! Rigid, or Character: the velocity for moveAndSlide
  Vec3f getVelocity(const SceneNode* node) const;
  void setVelocity(const SceneNode* node, const Vec3f& velocity);
  // --- Rigid ---
  Vec3f getAngularVelocity(const SceneNode* node) const;
  void setAngularVelocity(const SceneNode* node, const Vec3f& velocity);
  //! offset: from the node's origin; nullptr: at the centre of mass
  void applyImpulse(const SceneNode* node, const Vec3f& impulse, const Vec3f* offset = nullptr);
  void applyForce(const SceneNode* node, const Vec3f& force, const Vec3f* offset = nullptr);
  // --- Character ---
  //! moves it by its velocity for dt seconds (PhysicsWorld::moveAndSlide), and its node with it
  const PhysicsWorld::Motion& moveAndSlide(SceneNode* node, double dt);
  const PhysicsWorld::Motion& getMotion(const SceneNode* node) const;
  // --- Area ---
  //! the nodes of the bodies in it, as of the last step
  std::vector<SceneNode*> getOverlaps(const SceneNode* area) const;

  //! the first body on the way; exclude: the bodies of these nodes don't count
  bool castRay(const Vec3f& from, const Vec3f& to, RayHit& hit, unsigned mask = ~0u, const std::vector<const SceneNode*>& exclude = {}) const;
  //! the node of a body; nullptr if it's gone
  SceneNode* getNode(PhysicsWorld::BodyId id) const;

private:
  //! a node that is a body
  struct Entry{
    SceneNode* node = nullptr;
    PhysicsBody body;
    //! 0: it couldn't be made
    PhysicsWorld::BodyId id = 0;
    //! the colliders' nodes, and their places below the body's
    std::vector<std::pair<SceneNode*, Matrix>> colliders;
    //! the node's place in the world when both were last the same
    Matrix place;
    //! from the body's place, which has no scale, to the node's
    Matrix rest;
    //! Character
    Vec3f velocity;
    //! Area: what is in it
    std::vector<SceneNode*> inside;
    //! no step yet: it is put where its node is moved to
    bool fresh = true;
  };

  Entry* find(const SceneNode* node);
  const Entry* find(const SceneNode* node) const;
  //! the entries of the bodies at and below a node; body: the one above
  void collect(SceneNode* node, Entry* body);
  //! the nearest body above a node
  Entry* above(const SceneNode* node);
  //! makes the entry's body, in place of the one it has
  void build(Entry& entry);
  bool follow(Entry& entry);
  void updateAreas();

  std::function<void(const std::string&)> mWarn;
  Level* mLevel = nullptr;
  std::unique_ptr<PhysicsWorld> mWorld;
  //! in the order they were added, those above first
  std::vector<std::unique_ptr<Entry>> mEntries;
  std::map<const SceneNode*, Entry*> mByNode;
  std::map<PhysicsWorld::BodyId, Entry*> mById;
  std::vector<AreaEvent> mEvents;
};

}

#endif
