//Jolt's own header comes first
#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <Jolt/RegisterTypes.h>

#include "physicsworld.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace CGE{

namespace{

const float PI = 3.14159265f;
const float RADIANS = PI/180;
//! Jolt rounds the edges of its shapes by this much inside of them, which makes collisions faster
const float ROUNDING = 0.05f;
//! the smallest length of a shape's side
const float SMALLEST = 1e-4f;

//! Jolt's allocator and its table of types, as long as someone needs them
struct Runtime{
  Runtime(){
    if (count++ > 0)
      return;
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
  }
  ~Runtime(){
    if (--count > 0)
      return;
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
  }
  static int count;
};

int Runtime::count = 0;

JPH::Vec3 to(const Vec3f& v){
  return JPH::Vec3(v.x, v.y, v.z);
}

Vec3f from(JPH::Vec3Arg v){
  return Vec3f(v.GetX(), v.GetY(), v.GetZ());
}

//! a matrix as a place, a turn, and the lengths of its axes
struct Pose{
  JPH::Vec3 position = JPH::Vec3::sZero();
  JPH::Quat rotation = JPH::Quat::sIdentity();
  Vec3f scale = Vec3f(1, 1, 1);
};

Pose poseOf(const Matrix& m){
  Pose pose;
  pose.position = JPH::Vec3(m.at(12), m.at(13), m.at(14));
  JPH::Vec3 x(m.at(0), m.at(1), m.at(2));
  JPH::Vec3 y(m.at(4), m.at(5), m.at(6));
  JPH::Vec3 z(m.at(8), m.at(9), m.at(10));
  pose.scale = Vec3f(x.Length(), y.Length(), z.Length());
  //axes at right angles; one that is missing or mirrored is made from the others
  if (x.Length() < 1e-9f || y.Length() < 1e-9f)
    return pose;
  x = x.Normalized();
  y -= x*x.Dot(y);
  if (y.Length() < 1e-9f)
    return pose;
  y = y.Normalized();
  z = x.Cross(y);
  pose.rotation = JPH::Mat44(JPH::Vec4(x, 0), JPH::Vec4(y, 0), JPH::Vec4(z, 0), JPH::Vec4(0, 0, 0, 1)).GetQuaternion().Normalized();
  return pose;
}

Matrix matrixOf(JPH::Vec3Arg position, JPH::QuatArg rotation){
  JPH::Mat44 m = JPH::Mat44::sRotationTranslation(rotation, position);
  Matrix result(Matrix::Identity);
  for (int c = 0; c < 4; ++c){
    for (int r = 0; r < 3; ++r)
      result.at(4*c+r) = m(r, c);
  }
  return result;
}

Matrix matrixOf(JPH::Mat44Arg m){
  Matrix result(Matrix::Identity);
  for (int c = 0; c < 4; ++c){
    for (int r = 0; r < 3; ++r)
      result.at(4*c+r) = m(r, c);
  }
  return result;
}

JPH::ShapeRefC failed(std::string& error, const std::string& reason){
  error = reason;
  return nullptr;
}

JPH::ShapeRefC finish(const JPH::ShapeSettings& settings, std::string& error){
  JPH::ShapeSettings::ShapeResult result = settings.Create();
  if (result.HasError())
    return failed(error, result.GetError().c_str());
  return result.Get();
}

JPH::ShapeRefC makeHull(const JPH::Array<JPH::Vec3>& points, std::string& error){
  if (points.size() < 4)
    return failed(error, "a convex hull needs at least 4 points");
  JPH::ConvexHullShapeSettings settings(points, ROUNDING);
  settings.SetEmbedded();
  //too many corners: a coarser hull
  for (float tolerance = 1e-3f; ; tolerance *= 4){
    settings.mHullTolerance = tolerance;
    settings.ClearCachedResult();
    JPH::ShapeRefC shape = finish(settings, error);
    if (shape || tolerance > 1)
      return shape;
  }
}

//! a collider's shape at a place relative to its body; nullptr (with the reason) if it can't be made
/*! moving: a mesh becomes its hull. */
JPH::ShapeRefC makeShape(const Collider& collider, const Matrix& place, bool moving, Pose& pose, std::string& error){
  pose = poseOf(place);
  const Vec3f& scale = pose.scale;
  float round = (std::max)(scale.x, scale.z);
  switch (collider.shape){
    case Collider::Shape::Box:{
      Vec3f half(fabsf(collider.size.x)*scale.x/2, fabsf(collider.size.y)*scale.y/2, fabsf(collider.size.z)*scale.z/2);
      half = Vec3f((std::max)(half.x, SMALLEST), (std::max)(half.y, SMALLEST), (std::max)(half.z, SMALLEST));
      JPH::BoxShapeSettings settings(to(half), (std::min)(ROUNDING, (std::min)(half.x, (std::min)(half.y, half.z))/2));
      settings.SetEmbedded();
      return finish(settings, error);
    }
    case Collider::Shape::Sphere:{
      JPH::SphereShapeSettings settings((std::max)(collider.radius*(std::max)(round, scale.y), SMALLEST));
      settings.SetEmbedded();
      return finish(settings, error);
    }
    case Collider::Shape::Capsule:{
      float radius = (std::max)(collider.radius*round, SMALLEST);
      float half = collider.height*scale.y/2-radius;
      if (half < SMALLEST){
        JPH::SphereShapeSettings settings(radius);
        settings.SetEmbedded();
        return finish(settings, error);
      }
      JPH::CapsuleShapeSettings settings(half, radius);
      settings.SetEmbedded();
      return finish(settings, error);
    }
    case Collider::Shape::Cylinder:{
      float radius = (std::max)(collider.radius*round, SMALLEST);
      float half = (std::max)(collider.height*scale.y/2, SMALLEST);
      JPH::CylinderShapeSettings settings(half, radius, (std::min)(ROUNDING, (std::min)(half, radius)/2));
      settings.SetEmbedded();
      return finish(settings, error);
    }
    case Collider::Shape::Hull:
    case Collider::Shape::Mesh:{
      //the points take all of the place, so any scale is right
      JPH::Array<JPH::Vec3> points;
      points.reserve(collider.points.size());
      for (const Vec3f& p : collider.points)
        points.push_back(to(place*p));
      pose = Pose();
      if (points.empty())
        return failed(error, "it has no points");
      if (moving || collider.shape == Collider::Shape::Hull)
        return makeHull(points, error);
      //a mirroring place turns the triangles inside out
      Vec3f x(place.at(0), place.at(1), place.at(2)), y(place.at(4), place.at(5), place.at(6)), z(place.at(8), place.at(9), place.at(10));
      bool mirrored = x.cross(y).dot(z) < 0;
      JPH::TriangleList triangles;
      for (size_t i = 0; i+2 < points.size(); i += 3)
        triangles.push_back(JPH::Triangle(points[i], points[mirrored ? i+2 : i+1], points[mirrored ? i+1 : i+2]));
      JPH::MeshShapeSettings settings(triangles);
      settings.SetEmbedded();
      if (settings.mIndexedTriangles.empty())
        return failed(error, "it has no triangles");
      return finish(settings, error);
    }
    default:
      return failed(error, "it has no shape");
  }
}

//! what an object layer of Jolt stands for: Jolt asks for pairs of layers which collide
struct Layer{
  unsigned layer;
  unsigned mask;
  //! it doesn't move
  bool still;
};

//! the layers in use, by their numbers
class Layers : public JPH::BroadPhaseLayerInterface, public JPH::ObjectVsBroadPhaseLayerFilter, public JPH::ObjectLayerPairFilter{
public:
  JPH::ObjectLayer find(const Layer& layer){
    for (size_t i = 0; i < layers.size(); ++i){
      if (layers[i].layer == layer.layer && layers[i].mask == layer.mask && layers[i].still == layer.still)
        return (JPH::ObjectLayer)i;
    }
    layers.push_back(layer);
    return (JPH::ObjectLayer)(layers.size()-1);
  }

  JPH::uint GetNumBroadPhaseLayers() const override {return 2;}
  JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override {return JPH::BroadPhaseLayer(layers[layer].still ? 0 : 1);}
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override {return layer == JPH::BroadPhaseLayer(0) ? "still" : "moving";}
#endif
  bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer other) const override {return !layers[layer].still || other != JPH::BroadPhaseLayer(0);}
  bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override{
    const Layer& first = layers[a];
    const Layer& second = layers[b];
    return !(first.still && second.still) && ((first.mask & second.layer) != 0 || (second.mask & first.layer) != 0);
  }

  std::vector<Layer> layers;
};

//! what a mask sees
class MaskFilter : public JPH::ObjectLayerFilter{
public:
  MaskFilter(const Layers& all, unsigned bits) : layers(all), mask(bits) {}
  bool ShouldCollide(JPH::ObjectLayer layer) const override {return (layers.layers[layer].layer & mask) != 0;}

private:
  const Layers& layers;
  unsigned mask;
};

//! a car's wheels stand on what the car collides with
class WheelFilter : public JPH::ObjectLayerFilter{
public:
  WheelFilter(const Layers& all, JPH::ObjectLayer own) : layers(all), layer(own) {}
  bool ShouldCollide(JPH::ObjectLayer other) const override {return layers.ShouldCollide(layer, other);}

private:
  const Layers& layers;
  JPH::ObjectLayer layer;
};

//as Godot combines them
float combineFriction(const JPH::Body& a, const JPH::SubShapeID&, const JPH::Body& b, const JPH::SubShapeID&){
  return (std::min)(a.GetFriction(), b.GetFriction());
}

float combineBounce(const JPH::Body& a, const JPH::SubShapeID&, const JPH::Body& b, const JPH::SubShapeID&){
  return (std::min)(1.0f, a.GetRestitution()+b.GetRestitution());
}

struct Body{
  PhysicsBody info;
  JPH::ObjectLayer layer = 0;
  //! a character's own body, for the others; invalid for an area
  JPH::BodyID id;
  JPH::ShapeRefC shape;
  JPH::Ref<JPH::CharacterVirtual> character;
  PhysicsWorld::Motion motion;
  JPH::Ref<JPH::VehicleConstraint> vehicle;
  std::unique_ptr<WheelFilter> wheelFilter;
  //! an area's place, or where a kinematic body goes in the next step
  JPH::Vec3 position = JPH::Vec3::sZero();
  JPH::Quat rotation = JPH::Quat::sIdentity();
  bool moves = false;
};

}

struct PhysicsWorld::Impl{
  Impl() : temp(4*1024*1024), jobs(JPH::cMaxPhysicsJobs){
    system.Init(MAX_BODIES, 1, MAX_PAIRS, MAX_CONTACTS, layers, layers, layers);
    system.SetGravity(JPH::Vec3(0, -9.8f, 0));
    system.SetCombineFriction(combineFriction);
    system.SetCombineRestitution(combineBounce);
  }

  static const unsigned MAX_BODIES = 16384;
  static const unsigned MAX_PAIRS = 16384;
  static const unsigned MAX_CONTACTS = 8192;

  Body* find(BodyId id){
    auto found = bodies.find(id);
    return found == bodies.end() ? nullptr : found->second.get();
  }

  //! nullptr if it is another kind of body
  Body* find(BodyId id, PhysicsBody::Type type){
    Body* body = find(id);
    return body && body->info.type == type ? body : nullptr;
  }

  JPH::BodyInterface& interface_() {return system.GetBodyInterface();}
  const JPH::BodyInterface& interface_() const {return system.GetBodyInterface();}

  void removeVehicle(Body& body){
    if (!body.vehicle)
      return;
    system.RemoveStepListener(body.vehicle);
    system.RemoveConstraint(body.vehicle);
    body.vehicle = nullptr;
  }

  //first, so that it goes last
  Runtime runtime;
  Layers layers;
  JPH::TempAllocatorImplWithMallocFallback temp;
  //one thread: the web has no others, and small worlds gain nothing by them
  JPH::JobSystemSingleThreaded jobs;
  JPH::PhysicsSystem system;
  std::map<BodyId, std::unique_ptr<Body>> bodies;
  BodyId next = 1;
};

PhysicsWorld::PhysicsWorld() : mImpl(new Impl()){
}

PhysicsWorld::~PhysicsWorld(){
  while (!mImpl->bodies.empty())
    remove(mImpl->bodies.begin()->first);
}

void PhysicsWorld::setGravity(const Vec3f& gravity){
  mImpl->system.SetGravity(to(gravity));
}

Vec3f PhysicsWorld::getGravity() const{
  return from(mImpl->system.GetGravity());
}

PhysicsWorld::BodyId PhysicsWorld::add(const PhysicsBody& info, const std::vector<Shape>& shapes, const Matrix& place, std::string* error){
  typedef PhysicsBody::Type Type;
  std::string reason;
  auto refuse = [&](const std::string& why){
    if (error)
      *error = why;
    return (BodyId)0;
  };
  if (info.type == Type::None)
    return refuse("it is no body");
  Pose at = poseOf(place);
  Matrix toBody = matrixOf(JPH::Mat44::sRotationTranslation(at.rotation, at.position).InversedRotationTranslation());
  bool moving = info.type == Type::Character || info.type == Type::Rigid || info.type == Type::Area;

  std::vector<std::pair<JPH::ShapeRefC, Pose>> parts;
  for (const Shape& shape : shapes){
    Pose pose;
    JPH::ShapeRefC part = makeShape(shape.collider, toBody*shape.place, moving, pose, reason);
    if (!part)
      return refuse(reason);
    parts.emplace_back(part, pose);
  }
  std::unique_ptr<Body> body(new Body());
  body->info = info;
  if (parts.empty())
    return refuse("it has no collider");
  if (parts.size() == 1){
    const Pose& pose = parts[0].second;
    if (pose.position.IsNearZero() && pose.rotation.IsClose(JPH::Quat::sIdentity()))
      body->shape = parts[0].first;
    else{
      JPH::RotatedTranslatedShapeSettings settings(pose.position, pose.rotation, parts[0].first);
      settings.SetEmbedded();
      body->shape = finish(settings, reason);
    }
  }
  else{
    JPH::StaticCompoundShapeSettings settings;
    settings.SetEmbedded();
    for (const auto& part : parts)
      settings.AddShape(part.second.position, part.second.rotation, part.first);
    body->shape = finish(settings, reason);
  }
  if (body->shape && info.type == Type::Rigid && info.ownCentre){
    JPH::OffsetCenterOfMassShapeSettings settings(to(info.centre)-body->shape->GetCenterOfMass(), body->shape);
    settings.SetEmbedded();
    body->shape = finish(settings, reason);
  }
  if (!body->shape)
    return refuse(reason);

  Impl& impl = *mImpl;
  BodyId id = impl.next;
  body->position = at.position;
  body->rotation = at.rotation;
  //only what is pushed around looks for others: the mask of what stays or is moved doesn't count, as in Godot
  body->layer = impl.layers.find({info.layer, info.type == Type::Rigid ? info.mask : 0, info.type == Type::Static});
  if (info.type == Type::Character){
    JPH::CharacterVirtualSettings settings;
    settings.SetEmbedded();
    settings.mShape = body->shape;
    settings.mMaxSlopeAngle = (std::min)((std::max)(info.maxSlope, 0.0f), 89.0f)*RADIANS;
    //also seen by rays, areas and rigid bodies
    settings.mInnerBodyShape = body->shape;
    settings.mInnerBodyLayer = body->layer;
    //without it, it stumbles over the edges between a floor's triangles
    settings.mEnhancedInternalEdgeRemoval = true;
    settings.mBackFaceMode = JPH::EBackFaceMode::IgnoreBackFaces;
    //counted here, not by Jolt for the whole program: the same game has the same ones
    settings.mID = JPH::CharacterID(id);
    body->character = new JPH::CharacterVirtual(&settings, at.position, at.rotation, id, &impl.system);
    body->id = body->character->GetInnerBodyID();
    if (body->id.IsInvalid())
      return refuse("there are too many bodies");
  }
  else if (info.type != Type::Area){
    JPH::EMotionType motion = info.type == Type::Static ? JPH::EMotionType::Static : info.type == Type::Kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic;
    JPH::BodyCreationSettings settings(body->shape, at.position, at.rotation, motion, body->layer);
    settings.mUserData = id;
    settings.mFriction = (std::max)(info.friction, 0.0f);
    settings.mRestitution = (std::min)((std::max)(info.bounce, 0.0f), 1.0f);
    if (info.type == Type::Kinematic){
      //a mesh has no mass of its own, and this body needs none
      settings.mOverrideMassProperties = JPH::EOverrideMassProperties::MassAndInertiaProvided;
      settings.mMassPropertiesOverride.mMass = 1;
      settings.mMassPropertiesOverride.mInertia = JPH::Mat44::sIdentity();
    }
    else if (info.type == Type::Rigid){
      settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
      settings.mMassPropertiesOverride.mMass = (std::max)(info.mass, 1e-3f);
      settings.mGravityFactor = info.gravityScale;
      settings.mLinearDamping = (std::max)(info.linearDamp, 0.0f);
      settings.mAngularDamping = (std::max)(info.angularDamp, 0.0f);
      settings.mEnhancedInternalEdgeRemoval = true;
      if (info.continuous)
        settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
      if (info.lockRotation)
        settings.mAllowedDOFs = JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::TranslationZ;
    }
    body->id = impl.interface_().CreateAndAddBody(settings, info.type == Type::Rigid ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (body->id.IsInvalid())
      return refuse("there are too many bodies");
  }
  ++impl.next;
  impl.bodies[id] = std::move(body);
  return id;
}

void PhysicsWorld::remove(BodyId id){
  Body* body = mImpl->find(id);
  if (!body)
    return;
  mImpl->removeVehicle(*body);
  if (!body->character && !body->id.IsInvalid()){
    //what lies on it falls
    JPH::AABox bounds = mImpl->interface_().GetTransformedShape(body->id).GetWorldSpaceBounds();
    bounds.ExpandBy(JPH::Vec3::sReplicate(0.1f));
    mImpl->interface_().ActivateBodiesInAABox(bounds, {}, {});
    mImpl->interface_().RemoveBody(body->id);
    mImpl->interface_().DestroyBody(body->id);
  }
  mImpl->bodies.erase(id);
}

void PhysicsWorld::optimize(){
  mImpl->system.OptimizeBroadPhase();
}

void PhysicsWorld::step(double dt){
  if (dt <= 0)
    return;
  JPH::BodyInterface& bodies = mImpl->interface_();
  for (auto& entry : mImpl->bodies){
    Body& body = *entry.second;
    if (body.info.type != PhysicsBody::Type::Kinematic)
      continue;
    if (body.moves)
      bodies.MoveKinematic(body.id, body.position, body.rotation, (float)dt);
    else if (!bodies.GetLinearVelocity(body.id).IsNearZero() || !bodies.GetAngularVelocity(body.id).IsNearZero())
      bodies.SetLinearAndAngularVelocity(body.id, JPH::Vec3::sZero(), JPH::Vec3::sZero());
    body.moves = false;
  }
  //Jolt's steps aren't longer than a sixtieth of a second
  int steps = (std::max)(1, (int)ceil(dt*60-0.01));
  mImpl->system.Update((float)dt, steps, &mImpl->temp, &mImpl->jobs);
}

Matrix PhysicsWorld::getPlace(BodyId id) const{
  const Body* body = mImpl->find(id);
  if (!body)
    return Matrix(Matrix::Identity);
  if (body->character)
    return matrixOf(body->character->GetPosition(), body->character->GetRotation());
  if (body->id.IsInvalid())
    return matrixOf(body->position, body->rotation);
  JPH::RVec3 position;
  JPH::Quat rotation;
  mImpl->interface_().GetPositionAndRotation(body->id, position, rotation);
  return matrixOf(position, rotation);
}

void PhysicsWorld::setPlace(BodyId id, const Matrix& place){
  Body* body = mImpl->find(id);
  if (!body)
    return;
  Pose at = poseOf(place);
  body->position = at.position;
  body->rotation = at.rotation;
  body->moves = false;
  if (body->character){
    body->character->SetPosition(at.position);
    body->character->SetRotation(at.rotation);
  }
  else if (!body->id.IsInvalid())
    mImpl->interface_().SetPositionAndRotation(body->id, at.position, at.rotation,
      body->info.type == PhysicsBody::Type::Rigid ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
}

void PhysicsWorld::moveTo(BodyId id, const Matrix& place){
  Body* body = mImpl->find(id, PhysicsBody::Type::Kinematic);
  if (!body)
    return;
  Pose at = poseOf(place);
  body->position = at.position;
  body->rotation = at.rotation;
  body->moves = true;
}

Vec3f PhysicsWorld::getVelocity(BodyId id) const{
  const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid);
  return body ? from(mImpl->interface_().GetLinearVelocity(body->id)) : Vec3f();
}

void PhysicsWorld::setVelocity(BodyId id, const Vec3f& velocity){
  if (const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid))
    mImpl->interface_().SetLinearVelocity(body->id, to(velocity));
}

Vec3f PhysicsWorld::getAngularVelocity(BodyId id) const{
  const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid);
  return body ? from(mImpl->interface_().GetAngularVelocity(body->id)) : Vec3f();
}

void PhysicsWorld::setAngularVelocity(BodyId id, const Vec3f& velocity){
  if (const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid))
    mImpl->interface_().SetAngularVelocity(body->id, to(velocity));
}

void PhysicsWorld::applyImpulse(BodyId id, const Vec3f& impulse){
  if (const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid))
    mImpl->interface_().AddImpulse(body->id, to(impulse));
}

void PhysicsWorld::applyImpulse(BodyId id, const Vec3f& impulse, const Vec3f& offset){
  if (const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid))
    mImpl->interface_().AddImpulse(body->id, to(impulse), mImpl->interface_().GetPosition(body->id)+to(offset));
}

void PhysicsWorld::applyForce(BodyId id, const Vec3f& force){
  if (const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid))
    mImpl->interface_().AddForce(body->id, to(force));
}

void PhysicsWorld::applyForce(BodyId id, const Vec3f& force, const Vec3f& offset){
  if (const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid))
    mImpl->interface_().AddForce(body->id, to(force), mImpl->interface_().GetPosition(body->id)+to(offset));
}

bool PhysicsWorld::isSleeping(BodyId id) const{
  const Body* body = mImpl->find(id, PhysicsBody::Type::Rigid);
  return body && !mImpl->interface_().IsActive(body->id);
}

const PhysicsWorld::Motion& PhysicsWorld::getMotion(BodyId id) const{
  static const Motion none;
  const Body* body = mImpl->find(id);
  return body ? body->motion : none;
}

const PhysicsWorld::Motion& PhysicsWorld::moveAndSlide(BodyId id, Vec3f& velocity, double dt){
  Body* body = mImpl->find(id, PhysicsBody::Type::Character);
  if (!body || dt <= 0)
    return getMotion(id);
  JPH::CharacterVirtual& character = *body->character;
  const JPH::Vec3 up = JPH::Vec3::sAxisY();
  bool wasOnFloor = body->motion.onFloor;
  //what it stands on carries it
  JPH::Vec3 ground = JPH::Vec3::sZero();
  if (wasOnFloor){
    character.UpdateGroundVelocity();
    ground = character.GetGroundVelocity();
  }
  character.SetLinearVelocity(to(velocity)+ground);
  JPH::CharacterVirtual::ExtendedUpdateSettings settings;
  settings.mStickToFloorStepDown = up*-(std::max)(body->info.snap, 0.0f);
  settings.mWalkStairsStepUp = up*(std::max)(body->info.stepHeight, 0.0f);
  character.ExtendedUpdate((float)dt, mImpl->system.GetGravity(), settings, {}, MaskFilter(mImpl->layers, body->info.mask), {}, {}, mImpl->temp);

  Motion& motion = body->motion;
  motion = Motion();
  motion.onFloor = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
  if (motion.onFloor)
    motion.floorNormal = from(character.GetGroundNormal());
  JPH::Vec3 left = to(velocity);
  //on the floor, the velocity down is gone; standing on a slope isn't sliding down on it
  if (motion.onFloor && left.GetY() < 0)
    left.SetY(0);
  float cosSlope = cosf(body->info.maxSlope*RADIANS)-1e-3f;
  for (const JPH::CharacterContact& contact : character.GetActiveContacts()){
    if (!contact.mHadCollision || contact.mWasDiscarded || contact.mIsSensorB)
      continue;
    motion.contacts.push_back({(BodyId)contact.mUserData, from(contact.mPosition), from(contact.mSurfaceNormal)});
    JPH::Vec3 normal = contact.mSurfaceNormal;
    if (normal.GetY() >= cosSlope)
      continue;
    if (normal.GetY() <= -cosSlope)
      motion.onCeiling = true;
    else{
      if (!motion.onWall)
        motion.wallNormal = from(normal);
      motion.onWall = true;
      //a leaning wall doesn't lift what stands on the floor
      if (motion.onFloor){
        normal.SetY(0);
        normal = normal.NormalizedOr(JPH::Vec3::sZero());
      }
    }
    float into = (left+ground-contact.mLinearVelocity).Dot(normal);
    if (into < 0)
      left -= normal*into;
  }
  if (wasOnFloor && !motion.onFloor)
    left += ground;
  velocity = from(left);
  return motion;
}

bool PhysicsWorld::setVehicle(BodyId id, const Vehicle& vehicle){
  Body* body = mImpl->find(id, PhysicsBody::Type::Rigid);
  if (!body || vehicle.wheels.empty())
    return false;
  mImpl->removeVehicle(*body);
  JPH::VehicleConstraintSettings settings;
  settings.SetEmbedded();
  settings.mForward = JPH::Vec3(0, 0, -1);
  settings.mMaxPitchRollAngle = (std::min)(vehicle.maxLean, 180.0f)*RADIANS;
  JPH::Ref<JPH::WheeledVehicleControllerSettings> controller = new JPH::WheeledVehicleControllerSettings();
  controller->mEngine.mMaxTorque = vehicle.torque;
  controller->mEngine.mMaxRPM = vehicle.maxRpm;
  std::vector<int> driven;
  for (size_t i = 0; i < vehicle.wheels.size(); ++i){
    const Wheel& wheel = vehicle.wheels[i];
    JPH::Ref<JPH::WheelSettingsWV> part = new JPH::WheelSettingsWV();
    part->mPosition = to(wheel.position);
    part->mWheelForward = settings.mForward;
    part->mRadius = wheel.radius;
    part->mWidth = wheel.width;
    part->mSuspensionMinLength = wheel.minLength;
    part->mSuspensionMaxLength = wheel.maxLength;
    part->mSuspensionSpring.mFrequency = wheel.frequency;
    part->mSuspensionSpring.mDamping = wheel.damping;
    part->mMaxSteerAngle = wheel.maxSteer*RADIANS;
    if (!wheel.handBrake)
      part->mMaxHandBrakeTorque = 0;
    if (wheel.driven)
      driven.push_back((int)i);
    settings.mWheels.push_back(part.GetPtr());
  }
  for (size_t i = 0; i < driven.size(); i += 2){
    JPH::VehicleDifferentialSettings differential;
    differential.mLeftWheel = driven[i];
    differential.mRightWheel = i+1 < driven.size() ? driven[i+1] : -1;
    differential.mEngineTorqueRatio = 1.0f/((driven.size()+1)/2);
    controller->mDifferentials.push_back(differential);
  }
  settings.mController = controller;
  {
    JPH::BodyLockWrite lock(mImpl->system.GetBodyLockInterface(), body->id);
    if (!lock.Succeeded())
      return false;
    body->vehicle = new JPH::VehicleConstraint(lock.GetBody(), settings);
  }
  body->wheelFilter.reset(new WheelFilter(mImpl->layers, body->layer));
  JPH::Ref<JPH::VehicleCollisionTester> tester = new JPH::VehicleCollisionTesterCastCylinder(body->layer);
  tester->SetObjectLayerFilter(body->wheelFilter.get());
  body->vehicle->SetVehicleCollisionTester(tester);
  mImpl->system.AddConstraint(body->vehicle);
  mImpl->system.AddStepListener(body->vehicle);
  return true;
}

void PhysicsWorld::drive(BodyId id, float forward, float right, float brake, float handBrake){
  Body* body = mImpl->find(id);
  if (!body || !body->vehicle)
    return;
  ((JPH::WheeledVehicleController*)body->vehicle->GetController())->SetDriverInput(forward, right, brake, handBrake);
  if (forward != 0 || right != 0 || brake != 0 || handBrake != 0)
    mImpl->interface_().ActivateBody(body->id);
}

Matrix PhysicsWorld::getWheelPlace(BodyId id, int wheel) const{
  const Body* body = mImpl->find(id);
  if (!body || !body->vehicle || wheel < 0 || wheel >= (int)body->vehicle->GetWheels().size())
    return Matrix(Matrix::Identity);
  return matrixOf(body->vehicle->GetWheelWorldTransform((JPH::uint)wheel, JPH::Vec3::sAxisX(), JPH::Vec3::sAxisY()));
}

bool PhysicsWorld::castRay(const Vec3f& start, const Vec3f& end, RayHit& hit, unsigned mask, const std::vector<BodyId>& exclude) const{
  JPH::RRayCast ray(to(start), to(end-start));
  if (ray.mDirection.IsNearZero(1e-18f))
    return false;
  JPH::RayCastSettings settings;
  //a ray from inside of a shape leaves it without a hit, but hits a triangle from both sides
  settings.mTreatConvexAsSolid = false;
  settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
  JPH::IgnoreMultipleBodiesFilter ignored;
  for (BodyId id : exclude){
    const Body* body = mImpl->find(id);
    if (body && !body->id.IsInvalid())
      ignored.IgnoreBody(body->id);
  }
  JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> closest;
  mImpl->system.GetNarrowPhaseQuery().CastRay(ray, settings, closest, {}, MaskFilter(mImpl->layers, mask), ignored);
  if (!closest.HadHit())
    return false;
  JPH::RVec3 point = ray.GetPointOnRay(closest.mHit.mFraction);
  JPH::BodyLockRead lock(mImpl->system.GetBodyLockInterface(), closest.mHit.mBodyID);
  if (!lock.Succeeded())
    return false;
  JPH::Vec3 normal = lock.GetBody().GetWorldSpaceSurfaceNormal(closest.mHit.mSubShapeID2, point);
  if (normal.Dot(ray.mDirection) > 0)
    normal = -normal;
  hit.body = (BodyId)lock.GetBody().GetUserData();
  hit.position = from(point);
  hit.normal = from(normal);
  hit.fraction = closest.mHit.mFraction;
  return true;
}

std::vector<PhysicsWorld::BodyId> PhysicsWorld::getOverlaps(BodyId area) const{
  std::vector<BodyId> found;
  const Body* body = mImpl->find(area, PhysicsBody::Type::Area);
  if (!body)
    return found;
  JPH::RMat44 place = JPH::RMat44::sRotationTranslation(body->rotation, body->position).PreTranslated(body->shape->GetCenterOfMass());
  JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> all;
  mImpl->system.GetNarrowPhaseQuery().CollideShape(body->shape, JPH::Vec3::sOne(), place, JPH::CollideShapeSettings(), body->position, all, {},
    MaskFilter(mImpl->layers, body->info.mask));
  for (const JPH::CollideShapeResult& result : all.mHits)
    found.push_back((BodyId)mImpl->interface_().GetUserData(result.mBodyID2));
  std::sort(found.begin(), found.end());
  found.erase(std::unique(found.begin(), found.end()), found.end());
  return found;
}

// --- the colliders' outlines ---

std::vector<Vec3f> Collider::getOutline(const std::vector<Vec3f>& points) const{
  std::vector<Vec3f> lines;
  auto line = [&](const Vec3f& a, const Vec3f& b){
    lines.push_back(a);
    lines.push_back(b);
  };
  //a part of a circle around the axis u x v
  auto arc = [&](const Vec3f& centre, const Vec3f& u, const Vec3f& v, float start, float end){
    int segments = (int)ceilf((end-start)/(PI/12)-0.01f);
    Vec3f last;
    for (int i = 0; i <= segments; ++i){
      float a = start+(end-start)*i/segments;
      Vec3f p = centre+u*cosf(a)+v*sinf(a);
      if (i > 0)
        line(last, p);
      last = p;
    }
  };
  const Vec3f x(radius, 0, 0), y(0, radius, 0), z(0, 0, radius), centre;
  switch (shape){
    case Shape::Box:
      for (int axis = 0; axis < 3; ++axis){
        for (int i = 0; i < 4; ++i){
          float s = i & 1 ? 0.5f : -0.5f, t = i & 2 ? 0.5f : -0.5f;
          Vec3f a = axis == 0 ? Vec3f(-0.5f, s, t) : axis == 1 ? Vec3f(s, -0.5f, t) : Vec3f(s, t, -0.5f);
          Vec3f b = axis == 0 ? Vec3f(0.5f, s, t) : axis == 1 ? Vec3f(s, 0.5f, t) : Vec3f(s, t, 0.5f);
          line(Vec3f(a.x*size.x, a.y*size.y, a.z*size.z), Vec3f(b.x*size.x, b.y*size.y, b.z*size.z));
        }
      }
      break;
    case Shape::Sphere:
      arc(centre, x, y, 0, 2*PI);
      arc(centre, x, z, 0, 2*PI);
      arc(centre, y, z, 0, 2*PI);
      break;
    case Shape::Capsule:
    case Shape::Cylinder:{
      bool capsule = shape == Shape::Capsule;
      float half = capsule ? (std::max)(height/2-radius, 0.0f) : height/2;
      Vec3f top(0, half, 0), bottom(0, -half, 0);
      arc(top, x, z, 0, 2*PI);
      arc(bottom, x, z, 0, 2*PI);
      for (const Vec3f& side : {x, x*-1.0f, z, z*-1.0f})
        line(top+side, bottom+side);
      if (capsule){
        for (const Vec3f& side : {x, z}){
          arc(top, side, y, 0, PI);
          arc(bottom, side, y, PI, 2*PI);
        }
      }
      break;
    }
    case Shape::Hull:{
      Runtime runtime;
      JPH::Array<JPH::Vec3> corners;
      for (const Vec3f& p : points)
        corners.push_back(to(p));
      std::string error;
      JPH::ShapeRefC made = makeHull(corners, error);
      if (!made)
        break;
      const JPH::ConvexHullShape& hull = (const JPH::ConvexHullShape&)*made;
      Vec3f offset = from(hull.GetCenterOfMass());
      for (JPH::uint face = 0; face < hull.GetNumFaces(); ++face){
        JPH::uint indices[JPH::ConvexHullShape::cMaxPointsInHull];
        JPH::uint count = hull.GetFaceVertices(face, JPH::ConvexHullShape::cMaxPointsInHull, indices);
        for (JPH::uint i = 0; i < count; ++i){
          //each edge is in two faces, once in each direction
          JPH::uint next = indices[(i+1)%count];
          if (indices[i] < next)
            line(from(hull.GetPoint(indices[i]))+offset, from(hull.GetPoint(next))+offset);
        }
      }
      break;
    }
    case Shape::Mesh:
      for (size_t i = 0; i+2 < points.size(); i += 3){
        line(points[i], points[i+1]);
        line(points[i+1], points[i+2]);
        line(points[i+2], points[i]);
      }
      break;
    default:
      break;
  }
  return lines;
}

}
