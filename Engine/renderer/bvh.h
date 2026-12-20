#ifndef CGE_BVH_H
#define CGE_BVH_H

#include <cge_export.h>

#include <functional>
#include <vector>

#include "../math/vector.h"

namespace CGE{

//! A bounding volume hierarchy of triangles, for casting rays at them (the lightmap baker)
/*! Built once (binned by the surface area heuristic); then any number of
    threads may cast rays at it. Triangles are hit from both sides. */
class CGE_API TriangleBvh{
public:
  //! where a ray hits a triangle
  struct Hit{
    //! the distance along the ray's direction (in its lengths)
    float t = 0;
    //! the triangle's index, in the order given to build
    int triangle = -1;
    //! the barycentric coordinates: the point is a + u (b - a) + v (c - a)
    float u = 0;
    float v = 0;
    //! the ray hit the triangle's front, the side from which its corners run counter-clockwise
    bool front = false;
  };
  //! whether a hit at (triangle, u, v) stops the ray, e.g. not where an alpha mask is clear; empty: every hit does
  using Filter = std::function<bool(int triangle, float u, float v)>;

  //! builds the hierarchy over triangles, three corners each
  void build(const std::vector<Vec3f>& corners);
  int getNumTriangles() const {return (int)mTriangles.size();}
  //! the nearest hit from origin along dir with t from 0 to tMax; false if there's none
  bool intersect(const Vec3f& origin, const Vec3f& dir, float tMax, Hit& hit, const Filter& filter = Filter()) const;
  //! whether anything is hit from origin along dir with t from 0 to tMax
  bool occluded(const Vec3f& origin, const Vec3f& dir, float tMax, const Filter& filter = Filter()) const;
private:
  struct Node{
    float lo[3];
    float hi[3];
    //! a leaf's first triangle in mOrder, or an inner node's first child (the second follows it)
    int first;
    //! a leaf's triangles; 0 for an inner node
    int count;
  };
  //! a triangle as the intersection test wants it: a corner and the two edges from it
  struct Tri{
    Vec3f a, e1, e2;
  };
  void buildNode(int index, int first, int count, std::vector<Vec3f>& centroids, std::vector<Vec3f>& lo, std::vector<Vec3f>& hi);
  bool traverse(const Vec3f& origin, const Vec3f& dir, float tMax, Hit* hit, const Filter& filter) const;
  std::vector<Node> mNodes;
  //! the triangles' indices in the leaves' order
  std::vector<int> mOrder;
  std::vector<Tri> mTriangles;
};

}

#endif
