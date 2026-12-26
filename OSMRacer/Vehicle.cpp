#include "Vehicle.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <math/matrixstack.h>
#include <renderer/drawcontext.h>
#include <renderer/screentext.h>
#include <system/engine.h>

using namespace CGE;

namespace{

const float START_HEIGHT = 2;
const float LENGTH = 3;
const float HEIGHT = 1;
const float WIDTH = 1.7f;
const float CHASSIS_WEIGHT = 1500;
const float WHEEL_WIDTH = 0.165f;
const float WHEEL_RADIUS = 0.381f;
//! in degrees (0.75 radians)
const float MAX_STEER = 43;

void draw(Gfx::DrawContext& ctx, const Forms::Shape& shape, const Matrix& place){
  MatrixStack& model = ctx.model();
  model.push();
  model.multiply(place);
  Forms::drawShape(ctx, shape);
  model.pop();
}

}

Vehicle::Vehicle(PhysicsWorld& world) : mWorld(world){
  PhysicsBody body;
  body.type = PhysicsBody::Type::Rigid;
  body.mass = CHASSIS_WEIGHT;
  body.friction = 0.3f;
  //low, as a car's, so that it doesn't tip over in a bend
  body.ownCentre = true;
  body.centre = Vec3f(0, -HEIGHT/2, 0);
  PhysicsWorld::Shape box;
  box.collider.shape = Collider::Shape::Box;
  box.collider.size = Vec3f(WIDTH, HEIGHT, LENGTH);
  box.place = Matrix(Matrix::Translation, Vec3f(0, START_HEIGHT+HEIGHT/2, 0));
  mAutobody = mWorld.add(body, {box}, box.place);

  //front left, front right, back left, back right; the car drives along -z
  PhysicsWorld::Vehicle vehicle;
  for (int i = 0; i < 4; ++i){
    bool front = i < 2;
    PhysicsWorld::Wheel wheel;
    //the wheels hang at the box's lower edge
    wheel.position = Vec3f(i%2 == 0 ? -WIDTH/2 : WIDTH/2, -HEIGHT/2+0.35f, front ? -LENGTH/2 : LENGTH/2);
    wheel.radius = WHEEL_RADIUS;
    wheel.width = WHEEL_WIDTH;
    wheel.minLength = 0.2f;
    wheel.maxLength = 0.5f;
    wheel.frequency = 2;
    wheel.damping = 0.6f;
    wheel.maxSteer = front ? MAX_STEER : 0;
    wheel.driven = front;
    wheel.handBrake = !front;
    vehicle.wheels.push_back(wheel);
  }
  vehicle.maxLean = 45;
  mWorld.setVehicle(mAutobody, vehicle);

  if (Gfx::RenderDevice* device = Engine::instance()->getRenderDevice()){
    mBodyShape = Forms::createBox(*device, WIDTH, HEIGHT, LENGTH);
    mWheelShape = Forms::createCylinder(*device, WHEEL_RADIUS, WHEEL_WIDTH, 32);
  }
}

Vec3f Vehicle::getPosition(){
  return mWorld.getPlace(mAutobody).getTranslation();
}

Vec3f Vehicle::getDirection(){
  Matrix mat = mWorld.getPlace(mAutobody);
  return Vec3f(mat.at(8), mat.at(9), mat.at(10));
}

void Vehicle::setPosition(const Vec3f& pos){
  Matrix place = mWorld.getPlace(mAutobody);
  place.at(12) = pos.x;
  place.at(13) = pos.y;
  place.at(14) = pos.z;
  mWorld.setPlace(mAutobody, place);
}

void Vehicle::render(Gfx::DrawContext& ctx, const Camera& cam){
  if (!mBodyShape || !mWheelShape)
    return;
  Material mat("vehicle");
  mat.setDiffuse(Color(1.0,1.0,0.0,1.0));
  mat.setAmbient(Color(0.7f,0.7f,0.0,1.0));
  ctx.setMaterial(mat);
  draw(ctx, *mBodyShape, mWorld.getPlace(mAutobody));
  mat.setDiffuse(Color(0.0,0.0,1.0,1.0));
  mat.setAmbient(Color(0.0,0.0,0.3f,1.0));
  ctx.setMaterial(mat);
  //the cylinder stands along its y axis, a wheel's axle is its x axis
  const Matrix lie(Matrix::Rotation, Vec3f(0,0,1), 3.14159265f/2);
  for (int i = 0; i < 4; ++i)
    draw(ctx, *mWheelShape, mWorld.getWheelPlace(mAutobody, i)*lie);
}

void Vehicle::simulate(float acceleration, float steering){
  char tmp[1024];
  Vec3f velocity = mWorld.getVelocity(mAutobody);
  float kmh = velocity.length()*3.6f;
  //the faster, the less it steers
  float factor = steering/(0.02f*kmh+1.0f);
  ScreenText* text = Engine::instance()->getScreenText(0);
  snprintf(tmp, sizeof(tmp), "Velocity: %f", kmh);
  text->print(10,480,tmp,0,0.1f);
  snprintf(tmp, sizeof(tmp), "Steering: %f", factor);
  text->print(10,500,tmp,0,0.1f);

  //the driver keeps the speed: the pedal towards it, or the brake if it is too fast or goes the other way
  float speed = -velocity.dot(getDirection());
  float missing = acceleration*WHEEL_RADIUS-speed;
  float pedal = (std::min)(fabsf(missing), 1.0f);
  bool slower = speed*missing < 0 && fabsf(speed) > 0.5f;
  if (acceleration == 0)
    mWorld.drive(mAutobody, 0, factor, pedal, 0);
  else if (slower)
    mWorld.drive(mAutobody, 0, factor, pedal*0.3f, 0);
  else
    mWorld.drive(mAutobody, missing > 0 ? pedal : -pedal, factor, 0, 0);
}
