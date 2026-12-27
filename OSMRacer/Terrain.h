#ifndef TERRAIN_H
#define TERRAIN_H

#include <memory>
#include <vector>

#include <system/types.h>
#include <common/OctreeStatic.h>
#include <physics/physicsworld.h>

namespace CGE{
  class Camera;
}

class TerrainChunk;

class Terrain{
public:
  Terrain(int16 width, int16 depth, float widthscale, float depthscale, uint8* heightdata, float heightscale);
  ~Terrain();
  void generateRandomHeights();
  void generateTerrainChunks(int chunksize);
  //! deletes the chunks, which have to go before the render device
  void releaseChunks();
  //! the ground as a static body
  void addTo(CGE::PhysicsWorld& world);
  void render(CGE::Gfx::DrawContext& ctx, const CGE::Camera& cam);
  float getHeight(float x, float z);
protected:
  static CGE::OctreeStatic<TerrainChunk*>::TraversalState renderCB(const std::vector<TerrainChunk*>& values, const CGE::BBox& box, uint8 flags, void* data);
  int16 mDepth;
  int16 mWidth;
  uint8* mHeightfield;
  CGE::Vec3f mScale;
  int16 mNumChunksX;
  int16 mNumChunksY;
  CGE::OctreeStatic<TerrainChunk*> mChunks;
  //! owns the chunks in mChunks
  std::vector<std::unique_ptr<TerrainChunk>> mChunkList;
};

#endif
