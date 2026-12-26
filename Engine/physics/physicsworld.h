#ifndef CGE_PHYSICSWORLD_H
#define CGE_PHYSICSWORLD_H

#include <cge_export.h>

#include <memory>
#include <string>
#include <vector>

#include "../math/matrix.h"
#include "bodies.h"

namespace CGE{

//! Bodies that collide, fall and are moved through each other: a simulation in fixed steps
/*! In metres, kilograms and seconds, with y up. The same calls give the same
    result on every platform. A body is named by its id, and lives until
    remove or the world's end; functions given an id that isn't there (any
    more) do nothing. All calls come from one thread.

    Made on Jolt Physics, whose types stay inside. */
class CGE_API PhysicsWorld{
public:
  //! 0 is no body
  typedef unsigned BodyId;

  //! a collider at a place in the world
  struct Shape{
    Collider collider;
    //! its place; it may be scaled
    Matrix place = Matrix(Matrix::Identity);
  };

  struct RayHit{
    BodyId body = 0;
    Vec3f position;
    //! the surface's, against the ray
    Vec3f normal;
    //! how far along the ray, 0 to 1
    float fraction = 1;
  };

  //! something a character touches
  struct Contact{
    BodyId body = 0;
    Vec3f position;
    //! towards the character
    Vec3f normal;
  };

  //! how a character's last moveAndSlide went
  struct Motion{
    bool onFloor = false;
    bool onWall = false;
    bool onCeiling = false;
    //! (0, 0, 0) if it isn't on a floor, or a wall
    Vec3f floorNormal;
    Vec3f wallNormal;
    std::vector<Contact> contacts;
  };

  struct Wheel{
    //! where the suspension is fixed to the body
    Vec3f position;
    float radius = 0.3f;
    float width = 0.2f;
    //! how far below that the wheel's centre hangs, pressed in and relaxed
    float minLength = 0.1f;
    float maxLength = 0.4f;
    //! the suspension's spring: its oscillations per second, and how much it is damped (0 to 1)
    float frequency = 1.5f;
    float damping = 0.5f;
    //! how far it steers, in degrees
    float maxSteer = 0;
    bool driven = false;
    bool handBrake = false;
  };

  //! what makes a rigid body a car; it drives along its -z axis
  struct Vehicle{
    //! the driven ones in pairs, left and right
    std::vector<Wheel> wheels;
    //! in Nm
    float torque = 500;
    float maxRpm = 6000;
    //! how far it can lean over, in degrees; 180: it can turn over
    float maxLean = 60;
  };

  PhysicsWorld();
  ~PhysicsWorld();
  PhysicsWorld(const PhysicsWorld&) = delete;
  PhysicsWorld& operator=(const PhysicsWorld&) = delete;

  //! (0, -9.8, 0) at first
  void setGravity(const Vec3f& gravity);
  Vec3f getGravity() const;

  //! adds a body at a place (a scale in it is ignored) that consists of the shapes
  /*! 0 (with the reason) if it can't be made. A Mesh is only a mesh for
      Static and Kinematic bodies; the others take its hull. */
  BodyId add(const PhysicsBody& body, const std::vector<Shape>& shapes, const Matrix& place, std::string* error = nullptr);
  void remove(BodyId id);
  //! after many were added: makes the queries faster
  void optimize();

  //! the time goes on by dt seconds
  void step(double dt);

  //! the body's place, without a scale
  Matrix getPlace(BodyId id) const;
  //! puts it somewhere else, at once
  void setPlace(BodyId id, const Matrix& place);
  //! Kinematic: gets there in the next step, and moves what is in its way
  void moveTo(BodyId id, const Matrix& place);

  // --- Rigid ---
  Vec3f getVelocity(BodyId id) const;
  void setVelocity(BodyId id, const Vec3f& velocity);
  //! in radians per second, around the vector
  Vec3f getAngularVelocity(BodyId id) const;
  void setAngularVelocity(BodyId id, const Vec3f& velocity);
  //! a push (kg m/s) at the centre of mass
  void applyImpulse(BodyId id, const Vec3f& impulse);
  //! a push at a point given from the body's origin in the world's directions
  void applyImpulse(BodyId id, const Vec3f& impulse, const Vec3f& offset);
  //! a force (N) that acts during the next step
  void applyForce(BodyId id, const Vec3f& force);
  void applyForce(BodyId id, const Vec3f& force, const Vec3f& offset);
  //! it lies still, and isn't simulated until something touches it
  bool isSleeping(BodyId id) const;

  // --- Character ---
  //! moves a character by velocity for dt seconds, sliding along what it hits; velocity becomes what is left of it
  /*! As Godot's move_and_slide: on a floor the velocity down is gone, at a
      wall or a ceiling the part into it. It is carried by the floor it
      stands on, and keeps the floor's velocity when it leaves it. Rigid
      bodies in its way are pushed. */
  const Motion& moveAndSlide(BodyId id, Vec3f& velocity, double dt);
  const Motion& getMotion(BodyId id) const;

  // --- vehicles ---
  //! makes a rigid body a car; false if it isn't one or the vehicle has no wheels
  bool setVehicle(BodyId id, const Vehicle& vehicle);
  //! the driver: forward -1 to 1 (backwards), right -1 to 1, the brakes 0 to 1
  void drive(BodyId id, float forward, float right, float brake, float handBrake);
  //! a wheel's place in the world, its axle along the x axis
  Matrix getWheelPlace(BodyId id, int wheel) const;

  // --- queries ---
  //! the first body on the way from one point to another; mask: the layers that count; exclude: these don't
  /*! A shape that the ray starts in isn't hit. */
  bool castRay(const Vec3f& from, const Vec3f& to, RayHit& hit, unsigned mask = ~0u, const std::vector<BodyId>& exclude = {}) const;
  //! the bodies in an area, by their ids, as they are now
  std::vector<BodyId> getOverlaps(BodyId area) const;

private:
  struct Impl;
  std::unique_ptr<Impl> mImpl;
};

}

#endif
