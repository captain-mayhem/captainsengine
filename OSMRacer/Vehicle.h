#ifndef VEHICLE_H
#define VEHICLE_H

#include <memory>

#include <math/matrix.h>
#include <physics/physicsworld.h>
#include <renderer/forms.h>
#include "GameObject.h"

namespace CGE{
  class Camera;
  namespace Gfx{
  class DrawContext;
  }
}

//! the car: a box on four wheels, driven at the front
class Vehicle : public GameObject{
public:
  Vehicle(CGE::PhysicsWorld& world);
  CGE::Vec3f getPosition() override;
  CGE::Vec3f getDirection() override;
  void setPosition(const CGE::Vec3f& pos);
  void render(CGE::Gfx::DrawContext& ctx, const CGE::Camera& cam);
  //! before a step: how fast the front wheels should turn (radians per second), and the steering, -1 (left) to 1
  void simulate(float acceleration, float steering);
protected:
  CGE::PhysicsWorld& mWorld;
  CGE::PhysicsWorld::BodyId mAutobody;
  std::unique_ptr<CGE::Forms::Shape> mBodyShape;
  std::unique_ptr<CGE::Forms::Shape> mWheelShape;
};

#endif
