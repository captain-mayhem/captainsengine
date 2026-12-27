
#include "Terrain.h"

#include "TerrainChunk.h"
#include <renderer/drawcontext.h>
#include <renderer/screentext.h>
#include <system/engine.h>

using namespace CGE;

Terrain::Terrain(int16 width, int16 depth, float widthscale, float depthscale, uint8* heightdata, float heightscale) :
  mWidth(width),mDepth(depth), mScale(widthscale,heightscale,depthscale){
  mHeightfield = new uint8[width*depth];
  memset(mHeightfield, 0, width*depth*sizeof(uint8));
  mChunks.setTraversalCB(renderCB);
}

Terrain::~Terrain(){
  delete [] mHeightfield;
}

void Terrain::generateRandomHeights(){
  for (int i = 0; i < mWidth*mDepth; ++i){
    mHeightfield[i] = (uint8)((float)rand()/RAND_MAX*100);
  }
}

void Terrain::releaseChunks(){
  mChunks.clear();
  mChunkList.clear();
}

void Terrain::generateTerrainChunks(int chunksize){
  //determine dimensions of octree
  mChunks.init(Vec3f(), Vec3f((float)mWidth, 0, (float)mDepth)*mScale, Vec3f((float)chunksize,0,(float)chunksize)*mScale);

  mNumChunksX = mWidth/chunksize;
  mNumChunksY = mDepth/chunksize;
  //mChunks = new TerrainChunk*[mNumChunksY];
  float y = -mDepth*mScale.z/2;
  for (int j = 0; j < mNumChunksY; ++j){
    //mChunks[j] = new TerrainChunk[mNumChunksX];
    float x = -mWidth*mScale.x/2;
    for (int i = 0; i < mNumChunksX; ++i){
      auto chunk = std::make_unique<TerrainChunk>();
      chunk->generate(chunksize+1,mScale.x,x,y);
      mChunks.insert(chunk->getBox(), chunk.get());
      mChunkList.push_back(std::move(chunk));
      x += chunksize*mScale.x;
    }
    y += chunksize*mScale.z;
  }
}

void Terrain::addTo(CGE::PhysicsWorld& world){
  PhysicsWorld::Shape ground;
  ground.collider.shape = Collider::Shape::Mesh;
  std::vector<Vec3f>& points = ground.collider.points;
  points.reserve((size_t)(mWidth-1)*(mDepth-1)*6);
  auto point = [&](int x, int z){
    return Vec3f((x-mWidth/2.0f)*mScale.x, mHeightfield[z*mWidth+x]*mScale.y, (z-mDepth/2.0f)*mScale.z);
  };
  for (int z = 0; z+1 < mDepth; ++z){
    for (int x = 0; x+1 < mWidth; ++x){
      for (const Vec3f& p : {point(x, z), point(x, z+1), point(x+1, z), point(x+1, z), point(x, z+1), point(x+1, z+1)})
        points.push_back(p);
    }
  }
  PhysicsBody body;
  body.type = PhysicsBody::Type::Static;
  world.add(body, {ground}, Matrix(Matrix::Identity));
}

static int count;
namespace{
struct Traversal{
  CGE::Gfx::DrawContext* ctx;
  const CGE::Camera* cam;
};
}

void Terrain::render(CGE::Gfx::DrawContext& ctx, const CGE::Camera& cam){
  count = 0;
  CGE::Material mat("terrain");
  mat.setDiffuse(CGE::Color(0,1,0,1));
  mat.setAmbient(CGE::Color(0,0.7f,0,1));
  ctx.setMaterial(mat);
  Traversal traversal = {&ctx, &cam};
  mChunks.traverse(&traversal);
  char buf[256];
  sprintf(buf, "Terrain chunks rendered: %i", count);
  CGE::ScreenText* fnt = CGE::Engine::instance()->getScreenText(0);
  fnt->print(20,720,buf,0);
}

CGE::OctreeStatic<TerrainChunk*>::TraversalState Terrain::renderCB(const std::vector<TerrainChunk*>& values, const CGE::BBox& box, uint8 flags, void* data){
  Traversal* traversal = (Traversal*)data;
  const CGE::Camera* cam = traversal->cam;
  OctreeStatic<TerrainChunk*>::TraversalState state = OctreeStatic<TerrainChunk*>::RECURSE_TO_END;

  //check if we do not pass through
  if (!(flags & OctreeStatic<TerrainChunk*>::PASS_THROUGH)){
    Frustum::Result res = cam->getFrustum().checkBox(box);
    if (res == Frustum::OUTSIDE)
      return OctreeStatic<TerrainChunk*>::STOP_RECURSION;
    if (res == Frustum::INTERSECT)
      state = OctreeStatic<TerrainChunk*>::RECURSE_FURTHER;
  }

  for (uint32 i = 0; i < values.size(); ++i){
    values[i]->render(*traversal->ctx, *cam);
    ++count;
  }

  return state;
}

float Terrain::getHeight(float x, float z){
  float xidx = x/mScale.x;
  float zidx = z/mScale.z;
  return 0;
}
