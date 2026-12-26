// PhysicsWorld: bodies that collide, characters, rays, areas, vehicles and the colliders' outlines

#include <cmath>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <physics/physicsworld.h>

using namespace CGE;

namespace{

typedef PhysicsBody::Type Type;
typedef Collider::Shape Shape;

const double STEP = 1.0/60;

Matrix at(float x, float y, float z){
  return Matrix(Matrix::Translation, Vector3D(x, y, z));
}

PhysicsBody body(Type type){
  PhysicsBody info;
  info.type = type;
  return info;
}

Collider box(float x, float y, float z){
  Collider collider;
  collider.shape = Shape::Box;
  collider.size = Vec3f(x, y, z);
  return collider;
}

Collider sphere(float radius){
  Collider collider;
  collider.shape = Shape::Sphere;
  collider.radius = radius;
  return collider;
}

Collider capsule(float radius, float height){
  Collider collider;
  collider.shape = Shape::Capsule;
  collider.radius = radius;
  collider.height = height;
  return collider;
}

//! a floor of triangles seen from above, rising along x by slope per unit
Collider floorMesh(float half, float slope = 0, int cells = 4){
  Collider collider;
  collider.shape = Shape::Mesh;
  auto point = [&](int i, int j){
    float x = half*(2.0f*i/cells-1), z = half*(2.0f*j/cells-1);
    return Vec3f(x, x*slope, z);
  };
  for (int i = 0; i < cells; ++i){
    for (int j = 0; j < cells; ++j){
      for (const Vec3f& p : {point(i, j), point(i, j+1), point(i+1, j), point(i+1, j), point(i, j+1), point(i+1, j+1)})
        collider.points.push_back(p);
    }
  }
  return collider;
}

class Physics : public testing::Test{
protected:
  unsigned add(const PhysicsBody& info, const Collider& collider, const Matrix& place = Matrix(Matrix::Identity)){
    std::string error;
    unsigned id = world.add(info, {{collider, place}}, place, &error);
    EXPECT_NE(id, 0u) << error;
    return id;
  }

  Vector3D where(unsigned id){
    return world.getPlace(id).getTranslation();
  }

  //! a character that walks with a velocity along the ground and falls
  void walk(unsigned id, float x, float z, int steps, bool gravity = true){
    for (int i = 0; i < steps; ++i){
      velocity.x = x;
      velocity.z = z;
      if (gravity && !world.getMotion(id).onFloor)
        velocity.y -= (float)(9.8*STEP);
      world.moveAndSlide(id, velocity, STEP);
      world.step(STEP);
    }
  }

  PhysicsWorld world;
  Vec3f velocity;
};

TEST_F(Physics, CapsuleLandsOnTriangles){
  add(body(Type::Static), floorMesh(10));
  unsigned id = add(body(Type::Character), capsule(0.25f, 1.8f), at(0.1f, 3, 0.1f));
  walk(id, 0, 0, 10);
  EXPECT_FALSE(world.getMotion(id).onFloor);
  EXPECT_LT(velocity.y, -1);
  walk(id, 0, 0, 80);
  EXPECT_TRUE(world.getMotion(id).onFloor);
  EXPECT_FALSE(world.getMotion(id).onWall);
  EXPECT_NEAR(world.getMotion(id).floorNormal.y, 1, 1e-3);
  EXPECT_NEAR(where(id).y, 0.9, 0.03);
  EXPECT_EQ(velocity.y, 0);
  //and stands still
  Vector3D before = where(id);
  walk(id, 0, 0, 60);
  EXPECT_TRUE(world.getMotion(id).onFloor);
  EXPECT_NEAR((where(id)-before).length(), 0, 1e-3);
}

TEST_F(Physics, SlidesAlongAWall){
  add(body(Type::Static), floorMesh(20));
  unsigned wall = add(body(Type::Static), box(1, 4, 40), at(2.5f, 2, 0));
  unsigned id = add(body(Type::Character), capsule(0.25f, 1.8f), at(0, 0.92f, 0));
  walk(id, 3, 3, 120);
  const PhysicsWorld::Motion& motion = world.getMotion(id);
  EXPECT_TRUE(motion.onFloor);
  EXPECT_TRUE(motion.onWall);
  EXPECT_NEAR(motion.wallNormal.x, -1, 1e-3);
  //the wall's face is at 2
  EXPECT_NEAR(where(id).x, 1.75, 0.04);
  EXPECT_NEAR(where(id).z, 6, 0.1);
  EXPECT_NEAR(velocity.x, 0, 1e-3);
  EXPECT_NEAR(velocity.z, 3, 1e-3);
  bool touched = false;
  for (const PhysicsWorld::Contact& contact : motion.contacts)
    touched = touched || contact.body == wall;
  EXPECT_TRUE(touched);
}

TEST_F(Physics, CeilingStopsAJump){
  add(body(Type::Static), box(10, 1, 10), at(0, -0.5f, 0));
  add(body(Type::Static), box(10, 1, 10), at(0, 2.7f, 0));
  unsigned id = add(body(Type::Character), capsule(0.25f, 1.8f), at(0, 0.92f, 0));
  walk(id, 0, 0, 5);
  velocity.y = 8;
  bool hit = false;
  for (int i = 0; i < 10 && !hit; ++i){
    world.moveAndSlide(id, velocity, STEP);
    hit = world.getMotion(id).onCeiling;
  }
  EXPECT_TRUE(hit);
  EXPECT_NEAR(velocity.y, 0, 1e-3);
}

TEST_F(Physics, WalksUpOnlyGentleSlopes){
  //30 and 60 degrees
  for (float degrees : {30.0f, 60.0f}){
    PhysicsWorld own;
    float slope = tanf(degrees*3.14159265f/180);
    ASSERT_NE(own.add(body(Type::Static), {{floorMesh(20), at(0, 0, 0)}}, at(0, 0, 0)), 0u);
    ASSERT_NE(own.add(body(Type::Static), {{floorMesh(20, slope), at(20, 20*slope, 0)}}, at(20, 20*slope, 0)), 0u);
    unsigned id = own.add(body(Type::Character), {{capsule(0.25f, 1.8f), at(-2, 0.92f, 0.3f)}}, at(-2, 0.92f, 0.3f));
    Vec3f speed;
    for (int i = 0; i < 180; ++i){
      speed.x = 3;
      if (!own.getMotion(id).onFloor)
        speed.y -= (float)(9.8*STEP);
      own.moveAndSlide(id, speed, STEP);
    }
    float height = own.getPlace(id).getTranslation().y;
    if (degrees < 45){
      EXPECT_GT(height, 2.5f);
      EXPECT_TRUE(own.getMotion(id).onFloor);
      EXPECT_FALSE(own.getMotion(id).onWall);
    }
    else{
      EXPECT_LT(height, 1.3f);
      EXPECT_TRUE(own.getMotion(id).onWall);
    }
  }
}

TEST_F(Physics, StaysOnTheFloorDownhillAndDoesntSlide){
  add(body(Type::Static), floorMesh(20, tanf(30*3.14159265f/180)));
  unsigned id = add(body(Type::Character), capsule(0.25f, 1.8f), at(5, 5, 0.3f));
  walk(id, 0, 0, 60);
  ASSERT_TRUE(world.getMotion(id).onFloor);
  Vector3D before = where(id);
  walk(id, 0, 0, 120);
  EXPECT_NEAR((where(id)-before).length(), 0, 0.01);
  //downhill it is held on the floor in every step
  for (int i = 0; i < 60; ++i){
    walk(id, -3, 0, 1);
    EXPECT_TRUE(world.getMotion(id).onFloor) << i;
  }
}

TEST_F(Physics, StepsNeedAStepHeight){
  add(body(Type::Static), box(40, 1, 40), at(0, -0.5f, 0));
  add(body(Type::Static), box(10, 0.3f, 40), at(6, 0.15f, 0));
  PhysicsBody climber = body(Type::Character);
  climber.stepHeight = 0.4f;
  unsigned id = add(climber, capsule(0.25f, 1.8f), at(0, 0.92f, 0));
  unsigned other = add(body(Type::Character), box(0.5f, 1.8f, 0.5f), at(0, 0.92f, 5));
  walk(id, 3, 0, 60);
  EXPECT_NEAR(where(id).y, 1.2, 0.05);
  velocity = Vec3f();
  walk(other, 3, 0, 60);
  EXPECT_NEAR(where(other).y, 0.9, 0.05);
  EXPECT_TRUE(world.getMotion(other).onWall);
}

TEST_F(Physics, KinematicBodyCarriesACharacter){
  unsigned lift = add(body(Type::Kinematic), box(4, 0.5f, 4), at(0, -0.25f, 0));
  unsigned id = add(body(Type::Character), capsule(0.25f, 1.8f), at(0, 0.92f, 0));
  walk(id, 0, 0, 5);
  ASSERT_TRUE(world.getMotion(id).onFloor);
  for (int i = 1; i <= 60; ++i){
    world.moveTo(lift, at((float)(i*STEP), -0.25f, 0));
    walk(id, 0, 0, 1);
  }
  EXPECT_NEAR(where(lift).x, 1, 1e-3);
  EXPECT_NEAR(where(id).x, 1, 0.05);
  //the lift stops where it was told to go
  walk(id, 0, 0, 30);
  EXPECT_NEAR(where(lift).x, 1, 1e-3);
}

TEST_F(Physics, RigidBodyFallsRestsAndSleeps){
  add(body(Type::Static), floorMesh(10));
  unsigned id = add(body(Type::Rigid), box(1, 1, 1), at(0.2f, 3, 0.2f));
  EXPECT_FALSE(world.isSleeping(id));
  for (int i = 0; i < 30; ++i)
    world.step(STEP);
  EXPECT_NEAR(world.getVelocity(id).y, -4.9, 0.3);
  for (int i = 0; i < 180; ++i)
    world.step(STEP);
  EXPECT_NEAR(where(id).y, 0.5, 0.03);
  EXPECT_TRUE(world.isSleeping(id));
  world.applyImpulse(id, Vec3f(0, 3, 0));
  EXPECT_FALSE(world.isSleeping(id));
  EXPECT_NEAR(world.getVelocity(id).y, 3, 1e-3);
}

TEST_F(Physics, MassGravityAndForces){
  PhysicsBody info = body(Type::Rigid);
  info.mass = 2;
  info.gravityScale = 0;
  info.linearDamp = 0;
  info.angularDamp = 0;
  unsigned id = add(info, sphere(0.5f), at(0, 5, 0));
  world.applyForce(id, Vec3f(120, 0, 0));
  world.step(STEP);
  //for one step only
  world.step(STEP);
  EXPECT_NEAR(world.getVelocity(id).x, 1, 1e-3);
  EXPECT_NEAR(world.getVelocity(id).y, 0, 1e-5);
  //beside the centre, it turns
  world.applyImpulse(id, Vec3f(0, 0, 1), Vec3f(0.5f, 0, 0));
  EXPECT_LT(world.getAngularVelocity(id).y, -0.1f);
}

TEST_F(Physics, CentreOfMass){
  //a box that is heavy at one end tips over the edge of a table
  add(body(Type::Static), box(2, 1, 2), at(0, -0.5f, 0));
  PhysicsBody info = body(Type::Rigid);
  unsigned plain = add(info, box(1.8f, 0.2f, 0.4f), at(0.8f, 0.11f, -0.6f));
  info.ownCentre = true;
  info.centre = Vec3f(0.6f, 0, 0);
  unsigned heavy = add(info, box(1.8f, 0.2f, 0.4f), at(0.8f, 0.11f, 0.6f));
  EXPECT_NEAR(where(heavy).x, 0.8, 1e-5);
  for (int i = 0; i < 90; ++i)
    world.step(STEP);
  EXPECT_NEAR(where(plain).y, 0.1, 0.03);
  EXPECT_LT(where(heavy).y, -1);
}

TEST_F(Physics, BouncesAsHighAsItsBounce){
  add(body(Type::Static), box(10, 1, 10), at(0, -0.5f, 0));
  PhysicsBody info = body(Type::Rigid);
  info.bounce = 0.8f;
  info.linearDamp = 0;
  unsigned ball = add(info, sphere(0.25f), at(0, 2.25f, 0));
  unsigned stone = add(body(Type::Rigid), sphere(0.25f), at(3, 2.25f, 0));
  float highest[2] = {0, 0};
  for (int i = 0; i < 100; ++i){
    world.step(STEP);
    if (i > 45){
      highest[0] = (std::max)(highest[0], where(ball).y);
      highest[1] = (std::max)(highest[1], where(stone).y);
    }
  }
  EXPECT_NEAR(highest[0], 0.25+2*0.64, 0.15);
  EXPECT_LT(highest[1], 0.3f);
}

TEST_F(Physics, LayersAndMasks){
  PhysicsBody ground = body(Type::Static);
  ground.layer = 2;
  add(ground, box(20, 1, 20), at(0, -0.5f, 0));
  PhysicsBody blind = body(Type::Rigid);
  unsigned through = add(blind, sphere(0.5f), at(-3, 1, 0));
  PhysicsBody seeing = body(Type::Rigid);
  seeing.mask = 2;
  unsigned rests = add(seeing, sphere(0.5f), at(3, 1, 0));
  for (int i = 0; i < 90; ++i)
    world.step(STEP);
  EXPECT_LT(where(through).y, -3);
  EXPECT_NEAR(where(rests).y, 0.5, 0.03);
  PhysicsWorld::RayHit hit;
  EXPECT_FALSE(world.castRay(Vec3f(0, 5, 0), Vec3f(0, -5, 0), hit, 1));
  EXPECT_TRUE(world.castRay(Vec3f(0, 5, 0), Vec3f(0, -5, 0), hit, 2));
}

TEST_F(Physics, RayHitsTheNearest){
  unsigned ground = add(body(Type::Static), floorMesh(10));
  unsigned far = add(body(Type::Static), box(1, 1, 1), at(0.1f, 1, 0.1f));
  unsigned near = add(body(Type::Character), sphere(0.5f), at(0.1f, 3, 0.1f));
  PhysicsWorld::RayHit hit;
  Vec3f from(0.1f, 10, 0.1f), to(0.1f, -10, 0.1f);
  ASSERT_TRUE(world.castRay(from, to, hit));
  EXPECT_EQ(hit.body, near);
  //a character keeps a small distance (2 cm) around it
  EXPECT_NEAR(hit.position.y, 3.5, 0.021);
  EXPECT_NEAR(hit.normal.y, 1, 1e-3);
  EXPECT_NEAR(hit.fraction, 6.5/20, 2e-3);
  ASSERT_TRUE(world.castRay(from, to, hit, ~0u, {near}));
  EXPECT_EQ(hit.body, far);
  ASSERT_TRUE(world.castRay(from, to, hit, ~0u, {near, far}));
  EXPECT_EQ(hit.body, ground);
  EXPECT_NEAR(hit.position.y, 0, 1e-3);
  //triangles are hit from below too
  ASSERT_TRUE(world.castRay(Vec3f(3.1f, -2, 0.3f), Vec3f(3.1f, 2, 0.3f), hit));
  EXPECT_NEAR(hit.normal.y, -1, 1e-3);
  //what the ray starts in isn't hit, nor what is beyond its end
  EXPECT_FALSE(world.castRay(Vec3f(0.1f, 1, 0.1f), Vec3f(0.1f, 2, 0.1f), hit));
}

TEST_F(Physics, AreaKnowsWhatIsInIt){
  unsigned area = add(body(Type::Area), box(2, 2, 2), at(0, 0, 0));
  PhysicsBody floating = body(Type::Rigid);
  floating.gravityScale = 0;
  unsigned ball = add(floating, sphere(0.25f), at(5, 0, 0));
  unsigned walker = add(body(Type::Character), capsule(0.25f, 1), at(0.5f, 0, 0));
  EXPECT_EQ(world.getOverlaps(area), std::vector<unsigned>({walker}));
  world.setPlace(ball, at(1, 0, 0));
  EXPECT_EQ(world.getOverlaps(area), std::vector<unsigned>({ball, walker}));
  world.setPlace(area, at(5, 0, 0));
  EXPECT_TRUE(world.getOverlaps(area).empty());
  //nothing collides with it
  PhysicsWorld::RayHit hit;
  EXPECT_FALSE(world.castRay(Vec3f(5, 5, 0), Vec3f(5, -5, 0), hit));
}

TEST_F(Physics, ShapesTurnedScaledAndMirrored){
  std::string error;
  //a box twice as long, a unit above its body, turned upright with it
  Matrix place = at(0, 0, 5)*Matrix(Matrix::Rotation, Vector3D(0, 0, 1), 3.14159265f/2);
  Matrix shape = place*at(1, 0, 0)*Matrix(Matrix::Scale, Vector3D(2, 1, 1));
  unsigned id = world.add(body(Type::Static), {{box(1, 1, 1), shape}}, place, &error);
  ASSERT_NE(id, 0u) << error;
  PhysicsWorld::RayHit hit;
  ASSERT_TRUE(world.castRay(Vec3f(0, 10, 5), Vec3f(0, -10, 5), hit));
  EXPECT_NEAR(hit.position.y, 2, 1e-3);
  //a mirrored floor still carries
  Matrix mirror = at(20, 0, 0)*Matrix(Matrix::Scale, Vector3D(-1, 1, 1));
  ASSERT_NE(world.add(body(Type::Static), {{floorMesh(5), mirror}}, mirror, &error), 0u) << error;
  unsigned walker = add(body(Type::Character), capsule(0.25f, 1.8f), at(20.1f, 1.5f, 0.1f));
  walk(walker, 0, 0, 60);
  EXPECT_TRUE(world.getMotion(walker).onFloor);
  EXPECT_NEAR(where(walker).y, 0.9, 0.03);
}

TEST_F(Physics, MovingMeshesAndCompounds){
  add(body(Type::Static), box(40, 1, 40), at(0, -0.5f, 0));
  //a kinematic mesh stays one, a rigid one is its hull
  unsigned plate = add(body(Type::Kinematic), floorMesh(1), at(0, 2, 0));
  Collider pyramid;
  pyramid.shape = Shape::Mesh;
  Vec3f a(-1, 0, -1), b(1, 0, -1), c(1, 0, 1), d(-1, 0, 1), top(0, 1, 0);
  pyramid.points = {a, b, c, a, c, d, a, top, b, b, top, c, c, top, d, d, top, a};
  unsigned solid = add(body(Type::Rigid), pyramid, at(5, 1, 0));
  std::string error;
  unsigned dumbbell = world.add(body(Type::Rigid), {{sphere(0.5f), at(-1, 3, 5)}, {sphere(0.5f), at(1, 3, 5)}}, at(0, 3, 5), &error);
  ASSERT_NE(dumbbell, 0u) << error;
  for (int i = 0; i < 120; ++i){
    world.moveTo(plate, at(0, 2+(float)(i*STEP), 0));
    world.step(STEP);
  }
  EXPECT_NEAR(where(plate).y, 2+119*STEP, 1e-3);
  EXPECT_NEAR(where(solid).y, 0, 0.05);
  EXPECT_NEAR(where(dumbbell).y, 0.5, 0.05);
}

TEST_F(Physics, ManyCornersMakeACoarserHull){
  Collider ball;
  ball.shape = Shape::Hull;
  for (int i = 0; i < 60; ++i){
    for (int j = 1; j < 30; ++j){
      float u = i*3.14159265f/30, v = j*3.14159265f/30;
      ball.points.push_back(Vec3f(cosf(u)*sinf(v), cosf(v), sinf(u)*sinf(v)));
    }
  }
  add(body(Type::Static), ball);
  PhysicsWorld::RayHit hit;
  ASSERT_TRUE(world.castRay(Vec3f(0, 5, 0), Vec3f(0, -5, 0), hit));
  EXPECT_NEAR(hit.position.y, 1, 0.05);
}

TEST_F(Physics, WhatCantBeMade){
  std::string error;
  Matrix place(Matrix::Identity);
  EXPECT_EQ(world.add(body(Type::Static), {}, place, &error), 0u);
  EXPECT_NE(error, "");
  Collider empty;
  empty.shape = Shape::Mesh;
  EXPECT_EQ(world.add(body(Type::Static), {{empty, place}}, place, &error), 0u);
  EXPECT_EQ(error, "it has no points");
  empty.shape = Shape::Hull;
  empty.points = {Vec3f(0, 0, 0), Vec3f(1, 0, 0)};
  EXPECT_EQ(world.add(body(Type::Static), {{empty, place}}, place, &error), 0u);
  EXPECT_EQ(world.add(body(Type::None), {{box(1, 1, 1), place}}, place, &error), 0u);
  //a size of nothing is a very small one
  EXPECT_NE(world.add(body(Type::Rigid), {{box(0, 1, 1), place}}, place, &error), 0u) << error;
  //ids that aren't there do nothing
  world.remove(99);
  world.applyImpulse(99, Vec3f(1, 0, 0));
  Vec3f speed(1, 0, 0);
  EXPECT_FALSE(world.moveAndSlide(99, speed, STEP).onFloor);
}

TEST_F(Physics, RemovedBodiesAreGone){
  unsigned ground = add(body(Type::Static), box(10, 1, 10), at(0, -0.5f, 0));
  unsigned ball = add(body(Type::Rigid), sphere(0.5f), at(0, 0.5f, 0));
  unsigned walker = add(body(Type::Character), capsule(0.25f, 1.8f), at(3, 0.92f, 0));
  for (int i = 0; i < 120; ++i)
    world.step(STEP);
  ASSERT_TRUE(world.isSleeping(ball));
  world.remove(walker);
  PhysicsWorld::RayHit hit;
  ASSERT_TRUE(world.castRay(Vec3f(3, 5, 0), Vec3f(3, -5, 0), hit));
  EXPECT_EQ(hit.body, ground);
  //what lay on it wakes up and falls
  world.remove(ground);
  for (int i = 0; i < 60; ++i)
    world.step(STEP);
  EXPECT_LT(where(ball).y, -3);
}

TEST_F(Physics, CharacterPushesRigidBodies){
  add(body(Type::Static), box(40, 1, 40), at(0, -0.5f, 0));
  unsigned crate = add(body(Type::Rigid), box(0.6f, 0.6f, 0.6f), at(1.5f, 0.3f, 0));
  unsigned id = add(body(Type::Character), capsule(0.25f, 1.8f), at(0, 0.92f, 0));
  walk(id, 2, 0, 90);
  EXPECT_GT(where(crate).x, 2);
}

TEST_F(Physics, SameCallsSamePlaces){
  Vector3D ends[2];
  for (Vector3D& end : ends){
    PhysicsWorld own;
    own.add(body(Type::Static), {{floorMesh(10), at(0, 0, 0)}}, at(0, 0, 0));
    unsigned last = 0;
    for (int i = 0; i < 10; ++i){
      Matrix place = at(0.05f*i, 1+1.1f*i, 0.03f*i);
      last = own.add(body(Type::Rigid), {{box(1, 1, 1), place}}, place);
    }
    for (int i = 0; i < 200; ++i)
      own.step(STEP);
    end = own.getPlace(last).getTranslation();
  }
  EXPECT_EQ(ends[0].x, ends[1].x);
  EXPECT_EQ(ends[0].y, ends[1].y);
  EXPECT_EQ(ends[0].z, ends[1].z);
}

TEST_F(Physics, CarDrivesAndBrakes){
  add(body(Type::Static), floorMesh(500, 0, 20));
  PhysicsBody info = body(Type::Rigid);
  info.mass = 1500;
  unsigned car = add(info, box(1.7f, 1, 3), at(0, 1.2f, 0));
  PhysicsWorld::Vehicle vehicle;
  for (int i = 0; i < 4; ++i){
    PhysicsWorld::Wheel wheel;
    wheel.position = Vec3f(i%2 ? 0.8f : -0.8f, -0.3f, i < 2 ? -1.2f : 1.2f);
    wheel.radius = 0.38f;
    wheel.maxSteer = i < 2 ? 40.0f : 0.0f;
    wheel.driven = i < 2;
    wheel.handBrake = i >= 2;
    vehicle.wheels.push_back(wheel);
  }
  ASSERT_TRUE(world.setVehicle(car, vehicle));
  for (int i = 0; i < 60; ++i)
    world.step(STEP);
  //it stands on its wheels
  EXPECT_NEAR(world.getWheelPlace(car, 0).getTranslation().y, 0.38, 0.05);
  EXPECT_NEAR(world.getVelocity(car).length(), 0, 0.05);
  world.drive(car, 1, 0, 0, 0);
  for (int i = 0; i < 180; ++i)
    world.step(STEP);
  EXPECT_LT(where(car).z, -5);
  float speed = -world.getVelocity(car).z;
  EXPECT_GT(speed, 5);
  //to the right
  world.drive(car, 0.3f, 1, 0, 0);
  for (int i = 0; i < 60; ++i)
    world.step(STEP);
  EXPECT_GT(world.getVelocity(car).x, 0.5f);
  world.drive(car, 0, 0, 1, 0);
  for (int i = 0; i < 240; ++i)
    world.step(STEP);
  EXPECT_NEAR(world.getVelocity(car).length(), 0, 0.2);
  EXPECT_FALSE(world.setVehicle(99, vehicle));
}

TEST(Colliders, Outlines){
  auto lines = [](const Collider& collider){
    return collider.getOutline(collider.points);
  };
  std::vector<Vec3f> edges = lines(box(2, 4, 6));
  EXPECT_EQ(edges.size(), 24u);
  for (const Vec3f& p : edges){
    EXPECT_FLOAT_EQ(fabsf(p.x), 1);
    EXPECT_FLOAT_EQ(fabsf(p.y), 2);
    EXPECT_FLOAT_EQ(fabsf(p.z), 3);
  }
  for (const Vec3f& p : lines(sphere(2)))
    EXPECT_NEAR(p.length(), 2, 1e-4);
  float top = 0;
  for (const Vec3f& p : lines(capsule(0.5f, 3)))
    top = (std::max)(top, p.y);
  EXPECT_NEAR(top, 1.5, 1e-4);
  //a cube's hull has a cube's edges, and nothing of the point inside
  Collider hull;
  hull.shape = Shape::Hull;
  for (int i = 0; i < 8; ++i)
    hull.points.push_back(Vec3f(i & 1 ? 3.0f : 1.0f, i & 2 ? 1.0f : -1.0f, i & 4 ? 1.0f : -1.0f));
  hull.points.push_back(Vec3f(2, 0, 0));
  edges = lines(hull);
  EXPECT_EQ(edges.size(), 24u);
  for (const Vec3f& p : edges)
    EXPECT_NEAR(fabsf(p.x-2), 1, 1e-4);
  EXPECT_EQ(lines(floorMesh(1, 0, 1)).size(), 12u);
  EXPECT_TRUE(lines(Collider()).empty());
}

}
