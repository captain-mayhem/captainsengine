#include "bvh.h"

#include <algorithm>
#include <cmath>

using namespace CGE;

namespace{

const int kBins = 16;
const int kLeafSize = 4;
//! a leaf may hold this many triangles when no split is cheaper
const int kMaxLeafSize = 16;

float surface(const Vec3f& lo, const Vec3f& hi){
  Vec3f d = hi-lo;
  if (d.x < 0 || d.y < 0 || d.z < 0)
    return 0;
  return 2*(d.x*d.y+d.y*d.z+d.z*d.x);
}

void grow(Vec3f& lo, Vec3f& hi, const Vec3f& p){
  lo = Vec3f((std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z));
  hi = Vec3f((std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z));
}

const float kHuge = 3.4e38f;

}

void TriangleBvh::build(const std::vector<Vec3f>& corners){
  int n = (int)(corners.size()/3);
  mTriangles.resize(n);
  mOrder.resize(n);
  mNodes.clear();
  std::vector<Vec3f> centroids(n), lo(n), hi(n);
  for (int i = 0; i < n; ++i){
    const Vec3f& a = corners[3*i];
    const Vec3f& b = corners[3*i+1];
    const Vec3f& c = corners[3*i+2];
    mTriangles[i].a = a;
    mTriangles[i].e1 = b-a;
    mTriangles[i].e2 = c-a;
    lo[i] = hi[i] = a;
    grow(lo[i], hi[i], b);
    grow(lo[i], hi[i], c);
    centroids[i] = (a+b+c)/3.0f;
    mOrder[i] = i;
  }
  if (n == 0)
    return;
  mNodes.reserve(2*n);
  mNodes.push_back(Node());
  buildNode(0, 0, n, centroids, lo, hi);
}

void TriangleBvh::buildNode(int index, int first, int count, std::vector<Vec3f>& centroids, std::vector<Vec3f>& lo, std::vector<Vec3f>& hi){
  Vec3f boxLo(kHuge, kHuge, kHuge), boxHi(-kHuge, -kHuge, -kHuge);
  Vec3f cLo(kHuge, kHuge, kHuge), cHi(-kHuge, -kHuge, -kHuge);
  for (int i = first; i < first+count; ++i){
    int t = mOrder[i];
    grow(boxLo, boxHi, lo[t]);
    grow(boxLo, boxHi, hi[t]);
    grow(cLo, cHi, centroids[t]);
  }
  Node node;
  for (int k = 0; k < 3; ++k){
    node.lo[k] = boxLo[k];
    node.hi[k] = boxHi[k];
  }
  node.first = first;
  node.count = count;
  if (count <= kLeafSize){
    mNodes[index] = node;
    return;
  }
  //the cheapest split by the surface area heuristic over bins of the centroids, on each axis
  int bestAxis = -1, bestBin = 0;
  float bestCost = kHuge;
  for (int axis = 0; axis < 3; ++axis){
    float extent = cHi[axis]-cLo[axis];
    if (extent <= 0)
      continue;
    int binCount[kBins] = {};
    Vec3f binLo[kBins], binHi[kBins];
    for (int b = 0; b < kBins; ++b){
      binLo[b] = Vec3f(kHuge, kHuge, kHuge);
      binHi[b] = Vec3f(-kHuge, -kHuge, -kHuge);
    }
    float scale = kBins/extent;
    for (int i = first; i < first+count; ++i){
      int t = mOrder[i];
      int b = (std::min)(kBins-1, (int)((centroids[t][axis]-cLo[axis])*scale));
      ++binCount[b];
      grow(binLo[b], binHi[b], lo[t]);
      grow(binLo[b], binHi[b], hi[t]);
    }
    //the areas and counts left of each split, then right of it
    float leftArea[kBins], rightArea[kBins];
    int leftCount[kBins], rightCount[kBins];
    Vec3f l(kHuge, kHuge, kHuge), h(-kHuge, -kHuge, -kHuge);
    int sum = 0;
    for (int b = 0; b < kBins-1; ++b){
      sum += binCount[b];
      if (binCount[b] > 0){
        grow(l, h, binLo[b]);
        grow(l, h, binHi[b]);
      }
      leftArea[b] = surface(l, h);
      leftCount[b] = sum;
    }
    l = Vec3f(kHuge, kHuge, kHuge);
    h = Vec3f(-kHuge, -kHuge, -kHuge);
    sum = 0;
    for (int b = kBins-1; b > 0; --b){
      sum += binCount[b];
      if (binCount[b] > 0){
        grow(l, h, binLo[b]);
        grow(l, h, binHi[b]);
      }
      rightArea[b-1] = surface(l, h);
      rightCount[b-1] = sum;
    }
    for (int b = 0; b < kBins-1; ++b){
      if (leftCount[b] == 0 || rightCount[b] == 0)
        continue;
      float cost = leftArea[b]*leftCount[b]+rightArea[b]*rightCount[b];
      if (cost < bestCost){
        bestCost = cost;
        bestAxis = axis;
        bestBin = b;
      }
    }
  }
  float leafCost = surface(boxLo, boxHi)*count;
  if (bestAxis >= 0 && bestCost >= leafCost && count <= kMaxLeafSize){
    mNodes[index] = node;
    return;
  }
  int mid;
  if (bestAxis >= 0){
    float extent = cHi[bestAxis]-cLo[bestAxis];
    float scale = kBins/extent;
    int* split = std::partition(&mOrder[first], &mOrder[first]+count, [&](int t){
      return (std::min)(kBins-1, (int)((centroids[t][bestAxis]-cLo[bestAxis])*scale)) <= bestBin;
    });
    mid = (int)(split-&mOrder[0]);
  }
  else{
    //all centroids in one place: halved in their order
    mid = first+count/2;
  }
  int left = (int)mNodes.size();
  mNodes.push_back(Node());
  mNodes.push_back(Node());
  node.first = left;
  node.count = 0;
  mNodes[index] = node;
  buildNode(left, first, mid-first, centroids, lo, hi);
  buildNode(left+1, mid, first+count-mid, centroids, lo, hi);
}

bool TriangleBvh::intersect(const Vec3f& origin, const Vec3f& dir, float tMax, Hit& hit, const Filter& filter) const{
  return traverse(origin, dir, tMax, &hit, filter);
}

bool TriangleBvh::occluded(const Vec3f& origin, const Vec3f& dir, float tMax, const Filter& filter) const{
  return traverse(origin, dir, tMax, nullptr, filter);
}

bool TriangleBvh::traverse(const Vec3f& origin, const Vec3f& dir, float tMax, Hit* hit, const Filter& filter) const{
  if (mNodes.empty())
    return false;
  float d[3] = {dir.x, dir.y, dir.z};
  float inv[3];
  for (int k = 0; k < 3; ++k)
    inv[k] = d[k] != 0 ? 1.0f/d[k] : kHuge;
  float o[3] = {origin.x, origin.y, origin.z};
  //the distance to a node's box along the ray; kHuge if it's missed
  auto enter = [&](const Node& node, float limit){
    float t0 = 0, t1 = limit;
    for (int k = 0; k < 3; ++k){
      float a = (node.lo[k]-o[k])*inv[k];
      float b = (node.hi[k]-o[k])*inv[k];
      if (a > b)
        std::swap(a, b);
      t0 = a > t0 ? a : t0;
      t1 = b < t1 ? b : t1;
      if (t0 > t1)
        return kHuge;
    }
    return t0;
  };
  float best = tMax;
  bool found = false;
  int stack[128];
  int top = 0;
  if (enter(mNodes[0], best) == kHuge)
    return false;
  stack[top++] = 0;
  while (top > 0){
    const Node& node = mNodes[stack[--top]];
    if (node.count > 0){
      for (int i = node.first; i < node.first+node.count; ++i){
        int index = mOrder[i];
        const Tri& tri = mTriangles[index];
        //Moeller and Trumbore
        Vec3f p = dir.cross(tri.e2);
        float det = tri.e1.dot(p);
        if (std::fabs(det) < 1e-20f)
          continue;
        float invDet = 1.0f/det;
        Vec3f s = origin-tri.a;
        float u = s.dot(p)*invDet;
        if (u < 0 || u > 1)
          continue;
        Vec3f q = s.cross(tri.e1);
        float v = dir.dot(q)*invDet;
        if (v < 0 || u+v > 1)
          continue;
        float t = tri.e2.dot(q)*invDet;
        if (t <= 0 || t >= best)
          continue;
        if (filter && !filter(index, u, v))
          continue;
        if (!hit)
          return true;
        best = t;
        found = true;
        hit->t = t;
        hit->triangle = index;
        hit->u = u;
        hit->v = v;
        hit->front = det > 0;
      }
      continue;
    }
    //the nearer child is looked at first
    const Node& a = mNodes[node.first];
    const Node& b = mNodes[node.first+1];
    float ta = enter(a, best);
    float tb = enter(b, best);
    if (ta != kHuge && tb != kHuge){
      bool aFirst = ta <= tb;
      if (top+2 > 128)
        continue;
      stack[top++] = aFirst ? node.first+1 : node.first;
      stack[top++] = aFirst ? node.first : node.first+1;
    }
    else if (ta != kHuge && top < 128)
      stack[top++] = node.first;
    else if (tb != kHuge && top < 128)
      stack[top++] = node.first+1;
  }
  return found;
}
