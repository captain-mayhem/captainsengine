#include <system/engine.h>
#include <system/application.h>
#include <renderer/camera.h>
#include <renderer/drawcontext.h>
#include <renderer/light.h>
#include <renderer/renderdevice.h>
#include <input/keyboard.h>
#include <physics/physicsworld.h>
#include <system/script.h>

#include "OSMReader.h"
#include "MapChunk.h"
#include "OSMMapAdapter.h"
#include "SimpleMapAdapter.h"
#include "Utilities.h"
#include "GeoGen.h"
#include "Vehicle.h"
#include "StreetGenerator.h"
#include "FollowCam.h"
#include "Terrain.h"

using namespace CGE;

CGE::Camera* activeCam;
CGE::Camera cam;
FollowCam followCam;

Terrain test(256,256,4.0f,4.0f,nullptr,1.0f);
Vehicle* car = nullptr;
MapChunk map;
CGE::PhysicsWorld* world = nullptr;
// the physics goes on in steps of this many seconds; the time that is left over waits for the next update
double physicsStep = 0.01;
double physicsTime = 0;

void init(){
  //Vec3f ep = Vec3f(map.getCenter().x,map.getCenter().y,map.getCenter().z);
  //ep.normalize();
  cam.project(60,1,0.1f,5000);
  cam.lookAt(Vec3f(0,5,0), Vec3f(), Vec3f(0,0,-1));
  followCam.project(60,1,0.1f,5000);
  followCam.lookAt(Vec3f(0,5,0), Vec3f(), Vec3f(0,0,-1));
  //cam.lookAt(Vec3f(ep*200),Vec3f(),Vec3f(0,1,0));
}

void deinit(){
  delete car;
  car = nullptr;
  delete world;
  world = nullptr;
  //the globals live longer than the render device, their buffers must not
  map.releaseMeshes();
  test.releaseChunks();
}

void render(){
  CGE::Gfx::RenderDevice* device = CGE::Engine::instance()->getRenderDevice();
  CGE::Gfx::DrawContext& ctx = *CGE::Engine::instance()->getDrawContext();
  CGE::Gfx::PassDesc pass;
  pass.clearColor = {0.2f, 0.3f, 1.0f, 1.0f};
  if (!device->beginPass(pass))
    return;
  ctx.setDepth(true, true);
  ctx.setCull(CGE::Gfx::CullMode::Back);

  activeCam->activate(ctx);
  CGE::Light lit(CGE::Light::Directional, Vec3f(0.5,1,0));
  ctx.setLights({&lit});
  test.render(ctx, *activeCam);

  car->render(ctx, *activeCam);
  map.render(ctx, activeCam);
  ctx.clearLights();
  ctx.resetMaterial();
  ctx.setCull(CGE::Gfx::CullMode::Off);
  ctx.setDepth(false, false);
  device->endPass();
}

float acceleration = 0;
float steer = 0;

//! a key is held down for timeInterval seconds
void keyPress(int key, float timeInterval){
  switch(key){
    case KEY_W:
      cam.walk(50*timeInterval);
      break;
    case KEY_S:
      cam.walk(-50*timeInterval);
      break;
    case KEY_A:
      cam.strafe(-50*timeInterval);
      break;
    case KEY_D:
      cam.strafe(50*timeInterval);
      break;
    case KEY_I:
      cam.pitch(timeInterval);
      break;
    case KEY_K:
      cam.pitch(-timeInterval);
      break;
    case KEY_J:
      cam.yaw(timeInterval);
      break;
    case KEY_L:
      cam.yaw(-timeInterval);
      break;
    case KEY_UP:
      if (acceleration < 100)
        acceleration += 5.0f*timeInterval;
      break;
    case KEY_DOWN:
      if (acceleration > -100)
        acceleration -= 5.0f*timeInterval;
      break;
    case KEY_LEFT:
      if (steer > -1.0)
        steer -= 2.0f*timeInterval;
      break;
    case KEY_RIGHT:
      if (steer < 1.0)
        steer += 2.0f*timeInterval;
      break;
  }
}

void keyUp(int key){
  switch(key){
    case KEY_UP:
      //acceleration = 0;
      break;
    case KEY_DOWN:
      //acceleration = 0;
      break;
    case KEY_LEFT:
      steer = 0;
      break;
    case KEY_RIGHT:
      steer = 0;
      break;
  }
}

void keyDown(int key){
  switch(key){
    case KEY_ESCAPE:
      EXIT();
      break;
    case KEY_1:
      activeCam = &followCam;
      break;
    case KEY_2:
      activeCam = &cam;
      break;
  }
}

class OSMRacer : public CGE::IApplication{
public:
  void init(int argc, char** argv) override;
  void update(double dt) override;
  void render() override {::render();}
  void shutdown() override {deinit();}
  void onKeyDown(int key) override {keyDown(key);}
  void onKeyUp(int key) override {keyUp(key);}
};

void OSMRacer::update(double dt){
  static const int heldKeys[] = {KEY_W, KEY_S, KEY_A, KEY_D, KEY_I, KEY_K, KEY_J, KEY_L,
    KEY_UP, KEY_DOWN, KEY_LEFT, KEY_RIGHT};
  for (int key : heldKeys){
    if (Input::Keyboard::instance()->isPressed(key))
      keyPress(key, (float)dt);
  }
  for (physicsTime += dt; physicsTime >= physicsStep; physicsTime -= physicsStep){
    car->simulate(acceleration, steer);
    world->step(physicsStep);
  }
}

void OSMRacer::init(int argc, char** argv){
  double step = CGE::Script::instance()->getRealSetting("integration_interval")/1000;
  if (step > 0)
    physicsStep = step;
  world = new CGE::PhysicsWorld();
  world->setGravity(Vec3f(0,-9.81f,0));

  car = new Vehicle(*world);

  test.generateTerrainChunks(32);
  test.addTo(*world);
  
  OSMMapAdapter mapAdapter;
  mapAdapter.load("map2.osm", &map);
  //SimpleMapAdapter mapAdapter;
  //mapAdapter.load("testmaps/crossing.map", &map);
  
  StreetGenerator strgen(&map);
  strgen.buildStreets();

  activeCam = &cam;
  followCam.setTarget(car);

  ::init();
}

CGE_MAIN(OSMRacer)

