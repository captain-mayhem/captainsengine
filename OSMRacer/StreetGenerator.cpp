
#include "StreetGenerator.h"

#define _USE_MATH_DEFINES
#include <math.h>
#include <algorithm>
#include <mesh/SimpleMesh.h>

#ifndef M_PI
#define M_PI       3.14159265358979323846
#endif

using namespace CGE;

StreetGenerator::StreetGenerator(MapChunk* map) : mMap(map) {

}

StreetGenerator::~StreetGenerator(){

}

void StreetGenerator::buildStreets(){
  MapChunk::Iterator iter = mMap->getStreetNodeIterator();
  while (iter.hasNext()){
    Ptr<MapChunk::Node> currNode = iter.next();
    if (mIntersections.find(currNode) == mIntersections.end()){
      reorderGrah(currNode);
      calculateIntersections(currNode);
    }
  }
  iter = mMap->getStreetNodeIterator();
  while (iter.hasNext()){
    Ptr<MapChunk::Node> currNode = iter.next();
    generateStreetGeometry(currNode);
  }
}

void StreetGenerator::reorderGrah(Ptr<MapChunk::Node> node){
  if (node->succs_.empty())
    return;
  struct Neighbour{
    float angle;
    Ptr<GraphNode> node;
    MapChunk::StreetRef street;
  };
  std::vector<Neighbour> nodes(node->succs_.size());
  Ptr<MapChunk::Node> first = (Ptr<MapChunk::Node>)node->succs_[0];
  Vec3f v1 = Vec3f(first->mPos - node->mPos);
  v1.normalize();
  nodes[0] = {0.0f, node->succs_[0], node->mStreets[0]};
  //generate angles
  for (unsigned i = 1; i < node->succs_.size(); ++i){
    Ptr<MapChunk::Node> second = (Ptr<MapChunk::Node>)node->succs_[i];
    Vec3f v2 = Vec3f(second->mPos - node->mPos);
    v2.normalize();
    float angle = getAngle(v1,v2,mMap->getNormal());
    nodes[i] = {angle, node->succs_[i], node->mStreets[i]};
  }
  std::stable_sort(nodes.begin(), nodes.end(), [](const Neighbour& a, const Neighbour& b){return a.angle < b.angle;});
  //the first one, too: a node missing here would be deleted while others still point to it
  for (unsigned i = 0; i < node->succs_.size(); ++i){
    node->succs_[i] = nodes[i].node;
    //the streets' widths are looked up by the neighbour's index
    node->mStreets[i] = nodes[i].street;
  }
}

void StreetGenerator::calculateIntersections(Ptr<MapChunk::Node> node){
  mIntersections[node] = std::vector<Vec3f>();
  int valence = (int)node->succs_.size();
  if (valence == 0){
    return;
  }
  MapChunk::NodeRef n1 = (Ptr<MapChunk::Node>)node->succs_[node->succs_.size()-1];
  Vec3f v1 = n1->mPos - node->mPos;
  Ptr<StreetInfo> info = node->mStreets[node->succs_.size()-1];
  float thickness1 = calculateThinckness(*info);
  Vec3f s1 = v1.cross(mMap->getNormal()).normalized()*thickness1;
  Vec3f p1 = node->mPos-s1;
  if (valence == 1){
    Vec3f p2 = node->mPos+s1;
    mIntersections[node].push_back(p2);
    mIntersections[node].push_back(p1);
    return;
  }
  for (int i = 0; i < valence; ++i){
    MapChunk::NodeRef n2 = (Ptr<MapChunk::Node>)node->succs_[i];
    Vec3f v2 = n2->mPos - node->mPos;
    info = node->mStreets[i];
    float thickness2 = calculateThinckness(*info);
    Vec3f s2 = v2.cross(mMap->getNormal()).normalized()*thickness2;
    Vec3f p2 = node->mPos+s2;
    Vec3f result = intersectLine(p1, v1, p2, v2);
    //the borders of streets that go on almost straight, but with another width, meet far away
    if ((result-node->mPos).magnitude() > 3*(std::max)(thickness1, thickness2))
      result = (p1+p2)*0.5;
    mIntersections[node].push_back(result);
    v1 = v2;
    s1 = s2;
    p1 = node->mPos-s1;
    thickness1 = thickness2;
  }
}

float StreetGenerator::getAngle(const Vec3f& v1, const Vec3f& v2, const Vec3f& normal){
  //rounding can give a little more than 1, and no angle at all
  float angle = acos(std::clamp((float)v1.dot(v2), -1.0f, 1.0f));
  Vec3f axis = v1.cross(v2);
  if (axis.dot(normal) < 0){
    angle = (float)(2*M_PI-angle);
  }
  return angle;
}

#ifdef UNIX
#define _finite finite
#endif

//! a vertex of the street geometry, facing up
static SimpleMesh::Vertex streetVertex(const Vec3f& pos){
  SimpleMesh::Vertex vtx = {{pos.x, pos.y, pos.z}, {0, 1, 0}};
  return vtx;
}

Vec3f StreetGenerator::intersectLine(const Vec3f& p1, const Vec3f& dir1, const Vec3f& p2, const Vec3f& dir2){
  float my = ((p2.z - p1.z)*dir1.x + (p1.x - p2.x)*dir1.z)/(dir2.x*dir1.z-dir2.z*dir1.x);
  if (!_finite(my)){
    return (p1+p2)*0.5;
  }
  return p2+dir2*my;
}

void StreetGenerator::generateStreetGeometry(Ptr<MapChunk::Node> node){
  //generate street crossing geometry
  if (node->succs_.size() >= 3){
    BBox crossingbox;
    std::vector<SimpleMesh::Vertex> crossing(2*mIntersections[node].size()+1);
    crossing[0] = streetVertex(mIntersections[node][mIntersections[node].size() - 1]);
    crossingbox.addPoint(node->mPos);
    for (unsigned i = 0; i < mIntersections[node].size(); ++i){
      crossing[2*(i+1)-1] = streetVertex(mIntersections[node][i]);
      crossingbox.addPoint(mIntersections[node][i]);
      crossing[2*(i+1)] = streetVertex(node->mPos);
    }
    auto crossingmesh = std::make_unique<SimpleMesh>(*Engine::instance()->getRenderDevice(), crossing, std::vector<uint16_t>(), Gfx::PrimitiveType::TriangleStrip);
    Vec3f mx = crossingbox.getMax();
    Vec3f mn = crossingbox.getMin();
    crossingbox = BBox(mn-Vec3f(1,0.1f,1), mx+Vec3f(1,0.1f,1));
    mMap->addStreetMesh(crossingbox, std::move(crossingmesh));
  }

  //generate street geometry
  if (node->succs_.size() != mIntersections[node].size()){
    int i = 0;
    ++i;
  }
  for (unsigned i = 0; i < node->succs_.size(); ++i){
    Ptr<MapChunk::Node> destination = (Ptr<MapChunk::Node>)node->succs_[i];
    if (mGenerated[std::make_pair(node,destination)] == true)
      continue;
    unsigned j;
    for (j = 0; j < destination->succs_.size(); ++j){
      if (destination->succs_[j] == node)
        break;
    }
    Vec3f sr = mIntersections[node][i];
    Vec3f sl = mIntersections[node][(i+1)%mIntersections[node].size()];
    Vec3f er = mIntersections[destination][(j+1)%mIntersections[destination].size()];
    Vec3f el = mIntersections[destination][j];
    BBox box;
    box.addPoint(sr);
    box.addPoint(sl);
    box.addPoint(er);
    box.addPoint(el);
    std::vector<SimpleMesh::Vertex> vb = {streetVertex(el), streetVertex(sl), streetVertex(er), streetVertex(sr)};
    auto mesh = std::make_unique<SimpleMesh>(*Engine::instance()->getRenderDevice(), vb, std::vector<uint16_t>(), Gfx::PrimitiveType::TriangleStrip);
    Vec3f mx = box.getMax();
    Vec3f mn = box.getMin();
    box = BBox(mn-Vec3f(1,0.1f,1), mx+Vec3f(1,0.1f,1));
    mMap->addStreetMesh(box, std::move(mesh));
    mGenerated[std::make_pair(destination,node)] = true;
    mGenerated[std::make_pair(node,destination)] = true;
  }
}

float StreetGenerator::calculateThinckness(const StreetInfo& info){
  float base = 2.5f;
  //these are one lane for both directions
  if (info.streettype == StreetInfo::SERVICE_STREET)
    return 2.5f;
  if (info.streettype == StreetInfo::DRIVEWAY)
    return 1.5f;
  switch(info.streettype){
    case StreetInfo::MOTORWAY:
      base = 3.5f;
      break;
    case StreetInfo::FEDERAL_STREET:
      base = 3.0f;
      break;
    case StreetInfo::COUNTY_STREET:
      base = 2.8f;
      break;
    case StreetInfo::BIG_LOCAL_STREET:
      base = 2.6f;
      break;
    case StreetInfo::MEDIUM_LOCAL_STREET:
      base = 2.4f;
      break;
    case StreetInfo::SMALL_LOCAL_STREET:
      base = 2.1f;
      break;
  }
  float street = base*info.lanes;
  if (!info.oneway)
    street*=2;
  return street;
}
