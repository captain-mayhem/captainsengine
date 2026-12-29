
#include "OSMReader.h"
#include <float.h>
#include "system/engine.h"
#include "OSMMapAdapter.h"
#include "Utilities.h"

TR_CHANNEL(OSM_Reader)

OSMReader::OSMReader(const std::string& filename) : mState(START){
  mDoc.LoadFile(filename.c_str());
}

OSMReader::~OSMReader(){

}

void OSMReader::read(OSMMapAdapter* map){
  mMap = map;
  readNode(&mDoc);
}

void OSMReader::readNode(TiXmlNode* node){
  if (!node)
    return;
  bool ignoreChildren = false;
  int t = node->Type();
  switch(t){
    case TiXmlNode::ELEMENT:
      switch(mState){
        case START:
        case OSM:
          ignoreChildren = processElement(node);
          break;
        case NODE:
          ignoreChildren = processNode(node);
          break;
        case WAY:
          ignoreChildren = processWay(node);
          break;
      }
      break;
    default:
      break;
  }
  if (ignoreChildren)
    return;
  for(TiXmlNode* child = node->FirstChild(); child != NULL; child = child->NextSibling()){
    readNode(child);
  }
}

bool OSMReader::processElement(TiXmlNode* node){
  TR_USE(OSM_Reader);
  //CGE::Log << node->Value() << "\n";
  TiXmlElement* elem = node->ToElement();
  if (std::strcmp(node->Value(),"osm") == 0){
    mState = OSM;
    return false;
  }
  if (std::strcmp(node->Value(),"bounds") == 0){
    double minlat = readDoubleAttribute(elem, "minlat");
    double maxlat = readDoubleAttribute(elem, "maxlat");
    double minlon = readDoubleAttribute(elem, "minlon");
    double maxlon = readDoubleAttribute(elem, "maxlon");
    CGE::Vec3d minP = Utility::polarToCartesian(minlat, minlon)*Utility::SCALE;
    CGE::Vec3d maxP = Utility::polarToCartesian(maxlat, maxlon)*Utility::SCALE;
    mMap->setExtent(minP,maxP);
    return true;
  }
  if (std::strcmp(node->Value(),"node") == 0){
    uint64 id = readULongAttribute(elem, "id");
    double lat = readDoubleAttribute(elem, "lat");
    double lon = readDoubleAttribute(elem, "lon");
    CGE::Vec3d v = Utility::polarToCartesian(lat, lon)*Utility::SCALE;
    mState = NODE;
    for(TiXmlNode* child = node->FirstChild(); child != NULL; child = child->NextSibling()){
      readNode(child);
    }
    mState = OSM;
    mMap->addNode(v,id);
    return true;
  }
  if (std::strcmp(node->Value(),"way") == 0){
    mState = WAY;
    mCurrWay = WayInfo();
    mCurrWay.wayid = readULongAttribute(elem, "id");

    for(TiXmlNode* child = node->FirstChild(); child != NULL; child = child->NextSibling()){
      readNode(child);
    }

    //the tags come in any order, so what depends on two of them is decided here
    if (mCurrWay.driveway && mCurrWay.street.streettype == StreetInfo::SERVICE_STREET)
      mCurrWay.street.streettype = StreetInfo::DRIVEWAY;

    if (mCurrWay.waytype == WayInfo::STREET && !mCurrWay.area){
      mMap->addStreet(mCurrWay.wayid, mCurrWay.waynodes, mCurrWay.street);
    }

    mState = OSM;
    return true;
  }
  if (std::strcmp(node->Value(),"relation") == 0){
    return true;
  }
  TR_WARN("Unexpected xml value %s", node->Value());
  return true;
}

bool OSMReader::processNode(TiXmlNode* node){
  TR_USE(OSM_Reader);
  TiXmlElement* elem = node->ToElement();
  if (std::strcmp(node->Value(),"tag") == 0){
    std::pair<std::string,std::string> tag = readTag(elem);
    if (tag.first == "created_by" || tag.first == "converted_by" ||
      tag.first == "source" || tag.first == "class"){
      //not interesting
    }
    /*else if (tag.first == "amenity"){

    }
    else if (tag.first == "name"){

    }
    else if (tag.first == "is_in"){

    }
    else if (tag.first == "place"){

    }*/
    //CGE::Log << "Unexpected tag in xml file: " << tag.first << " - " << tag.second << "\n";
    return true;
  }
  TR_WARN("Unexpected xml value %s", node->Value());
  return true;
}

bool OSMReader::processWay(TiXmlNode* node){
  TR_USE(OSM_Reader);
  TiXmlElement* elem = node->ToElement();
  if (std::strcmp(node->Value(),"nd") == 0){
    uint64 ref = readULongAttribute(elem, "ref");
    mCurrWay.waynodes.push_back(ref);
    return true;
  }
  if (std::strcmp(node->Value(),"tag") == 0){
    std::pair<std::string,std::string> tag = readTag(elem);
    if (tag.first == "created_by" || tag.first == "source"){
      //uninteresting
    }
    else if(tag.first == "highway"){
      if (!isForCars(tag.second))
        return true;
      //we have really a street
      mCurrWay.waytype = WayInfo::STREET;
      //translate size
      if (tag.second == "primary"){
        mCurrWay.street.streettype = StreetInfo::FEDERAL_STREET;
      }
      else if (tag.second == "secondary"){
        mCurrWay.street.streettype = StreetInfo::COUNTY_STREET;
      }
      else if (tag.second == "residential"){
        mCurrWay.street.streettype = StreetInfo::MEDIUM_LOCAL_STREET;
      }
      else if (tag.second == "service"){
        mCurrWay.street.streettype = StreetInfo::SERVICE_STREET;
      }
      else{
        TR_WARN("Unexpected street qualifier: %s - %s", tag.first.c_str(), tag.second.c_str());
      }
    }
    else if(tag.first == "service"){
      mCurrWay.driveway = tag.second == "driveway";
    }
    else if(tag.first == "area"){
      mCurrWay.area = tag.second == "yes";
    }
    else if(tag.first == "name"){
      mCurrWay.street.name = tag.second;
    }
    else if (tag.first == "oneway"){
      if (tag.second == "yes")
        mCurrWay.street.oneway = true;
      else
        mCurrWay.street.oneway = false;
    }
    else{
      TR_WARN("Unexpected street tag in xml file: %s - %s", tag.first.c_str(), tag.second.c_str());
    }
    return true;
  }
  TR_WARN("Unexpected xml value %s", node->Value());
  return true;
}

bool OSMReader::isForCars(const std::string& highway){
  static const char* const others[] = {"footway", "path", "steps", "cycleway", "bridleway", "corridor", "elevator",
    "platform", "bus_stop", "school_bus_stop", "rest_area", "services", "proposed", "construction"};
  for (const char* other : others){
    if (highway == other)
      return false;
  }
  return true;
}

double OSMReader::readDoubleAttribute(TiXmlElement* element, const char* name){
  double value = 0;
  if (!element || !name)
    return value;
  element->Attribute(name, &value);
  return value;
}

#ifdef UNIX
#define _atoi64 atoll
#endif

uint64 OSMReader::readULongAttribute(TiXmlElement* element, const char* name){
  uint64 value = 0;
  if (!element || !name)
    return value;
  value = _atoi64(element->Attribute(name));
  return value;
}

std::pair<std::string,std::string> OSMReader::readTag(TiXmlElement* element){
  std::pair<std::string,std::string> res;
  res.first = element->Attribute("k");
  res.second = element->Attribute("v");
  return res;
}

