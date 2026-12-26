#include "Forward.h"
#include <renderer/scene.h>
#include <renderer/camera.h>
#include <renderer/light.h>
#include <renderer/drawcontext.h>
#include <renderer/renderdevice.h>
#include <system/engine.h>

using namespace CGE;

static Vec3f camPos;

static int compareLightDist(const void * a, const void * b){
  Light* l1 = *(Light**)a;
  Light* l2 = *(Light**)b;
  float l1dist = (Vec3f(l1->getPosition()) - camPos).length();
  float l2dist = (Vec3f(l2->getPosition()) - camPos).length();
  return (int)((l1dist - l2dist) * 100);
}

bool ForwardRenderer::createResources(Gfx::DrawContext& ctx){
  //lightmapped models draw the mixed lights' baked shadows
  mShadows.setUseShadowMasks(true);
  mShadowResources = mShadows.createResources(ctx);
  return mEnvironment.createResources(ctx) && mShadowResources;
}

void ForwardRenderer::releaseResources(Gfx::DrawContext& ctx){
  mShadows.releaseResources(ctx);
  mEnvironment.releaseResources(ctx);
  mShadowResources = false;
}

void ForwardRenderer::render(Gfx::DrawContext& ctx, const Gfx::PassDesc& output){
  if (!mScene)
    return;
  bool shadows = mShadowResources && mShadowsEnabled;
  if (shadows)
    mShadows.render(ctx, *mScene);
  if (Camera* cam = mScene->getActiveCam())
    cam->activate(ctx);
  if (ctx.getDevice().beginPass(mEnvironment.begin(ctx, *mScene, output))){
    mEnvironment.drawBackground(ctx, *mScene);
    render(ctx, Mesh::DRAW_ALL);
    ctx.getDevice().endPass();
  }
  mEnvironment.end(ctx, output);
  if (shadows)
    ctx.clearShadows();
}

void ForwardRenderer::render(Gfx::DrawContext& ctx, Mesh::DrawPart part){
  if (!mScene)
    return;
  Camera* cam = mScene->getActiveCam();
  if (cam)
    cam->activate(ctx);
  std::vector<Light*> lights = mScene->getLights();
  if (lights.size() > Gfx::MAX_LIGHTS && cam){
    camPos = cam->getPosition();
    qsort(lights.data(), lights.size(), sizeof(Light*), compareLightDist);
  }
  ctx.setLights(lights);
  if (mScene->hasAmbientLight())
    ctx.setAmbientLight(mScene->getAmbientLight(), mScene->getReflectedLight());
  ctx.setLightProbes(mScene->getLightProbes().get());
  ctx.setDepth(true, true);
  mScene->render(ctx, part);
  ctx.setLightProbes(nullptr);
  ctx.clearAmbientLight();
  ctx.clearLights();
}