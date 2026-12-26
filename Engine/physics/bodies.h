#ifndef CGE_PHYSICS_BODIES_H
#define CGE_PHYSICS_BODIES_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../math/vector.h"

namespace CGE{

//! A shape that bodies collide with, around the origin of what has it (e.g. a level's node)
struct CGE_API Collider{
  enum class Shape{
    None,
    //! size
    Box,
    //! radius
    Sphere,
    //! radius and height, along the y axis
    Capsule,
    //! radius and height, along the y axis
    Cylinder,
    //! the convex hull of points
    Hull,
    //! triangles, for what doesn't move (terrain, buildings)
    Mesh,
  };
  Shape shape = Shape::None;
  //! Box: the whole lengths of its sides
  Vec3f size = Vec3f(1, 1, 1);
  float radius = 0.5f;
  //! the whole height; a capsule's with both half spheres
  float height = 2;
  //! Hull: its points. Mesh: its triangles, three points each, counter-clockwise seen from outside
  std::vector<Vec3f> points;
  //! Hull and Mesh without points: the model file whose triangles are taken; empty: the model of the node itself
  std::string model;

  //! the shape's edges, two points each, to draw it; points: a Hull's or Mesh's (Level::getColliderPoints)
  std::vector<Vec3f> getOutline(const std::vector<Vec3f>& points) const;
};

//! How something takes part in the physics; the numbers mean what they mean in Godot
struct CGE_API PhysicsBody{
  enum class Type{
    None,
    //! stays where it is
    Static,
    //! is moved by the game, and moves what is in its way or stands on it (a door, a lift)
    Kinematic,
    //! is moved by the game through the world, sliding along what it hits (PhysicsWorld::moveAndSlide)
    Character,
    //! falls and is pushed around
    Rigid,
    //! nothing collides with it: it tells which bodies are in it
    Area,
  };
  Type type = Type::None;
  //! the layers it is in, and those it collides with, as bits
  /*! Rigid bodies, characters and areas see the layers in their mask (two
      rigid bodies collide if one of them sees the other); the mask of a
      static or kinematic body means nothing. */
  unsigned layer = 1;
  unsigned mask = 1;
  //! two bodies rub with the lower friction of the two, and bounce with the sum of their bounces
  float friction = 1;
  float bounce = 0;

  // --- Rigid ---
  float mass = 1;
  float gravityScale = 1;
  //! the share of the velocity lost per second
  float linearDamp = 0.1f;
  float angularDamp = 0.1f;
  bool lockRotation = false;
  //! for what is small and fast: it doesn't pass through thin things
  bool continuous = false;
  //! its centre of mass is at centre, from its origin, and not in the middle of its colliders
  bool ownCentre = false;
  Vec3f centre;

  // --- Character ---
  //! the steepest slope it can stand on, in degrees; what is steeper is a wall
  float maxSlope = 45;
  //! how far it is held down on the floor when it walks downhill
  float snap = 0.1f;
  //! the highest step it walks up by itself; 0: none
  float stepHeight = 0;
};

}

#endif
