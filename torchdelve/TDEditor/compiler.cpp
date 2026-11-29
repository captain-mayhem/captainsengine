//  ==================================================================
// |                         Torchdelve                               |
// |------------------------------------------------------------------|
// |                   A turn-based dungeon crawler                   |
// |                                                                  |
// | Marco Staginski                                                  |
// |------------------------------------------------------------------|
// | File: compiler.cpp                                               |
//  ==================================================================

#define _USE_MATH_DEFINES
#include <iostream>
#include <fstream>
#include <cassert>
#include <cctype>
#include <map>
#include <sstream>

#include "mesh/modelfile.h"
#include "renderer/level.h"
#include "renderer/material.h"

#include "../TDClient/common.h"
#include "compiler.h"

using std::ofstream;
using std::ios;
using std::cerr;
using std::cout;
using std::endl;

extern string path;

using namespace CGE;

namespace{

//! a monster as the compiler needs it
struct MonsterKind{
  int id;
  std::string model;
};

//! the monsters of data/monsters.dat by their code (short): their type id and
//! their model (models/monsters/<model>.obj, textures/monsters/<model>.jpg),
//! "model: <file>" or else the name in lower case without '_'
const std::map<std::string, MonsterKind>& monsterKinds(){
  static std::map<std::string, MonsterKind> kinds;
  if (!kinds.empty())
    return kinds;
  //TDEditor runs in its folder, next to TDClient
  std::ifstream in("../TDClient/data/monsters.dat");
  if (!in)
    cerr << "Could not load monsters.dat" << endl;
  std::string line;
  while (std::getline(in, line)){
    std::istringstream fields(line);
    std::string name, word, code;
    if (!(fields >> name))
      continue;
    MonsterKind kind;
    kind.id = 0;
    for (char c : name){
      if (c != '_')
        kind.model += (char)tolower((unsigned char)c);
    }
    while (fields >> word){
      if (word == "id:")
        fields >> kind.id;
      else if (word == "short:")
        fields >> code;
      else if (word == "model:")
        fields >> kind.model;
    }
    if (!code.empty())
      kinds[code] = kind;
  }
  return kinds;
}

}


//Constructor, takes map size
Compiler::Compiler(short width, short height){
  width_ = width;
  height_ = height;
}

//Destructor
Compiler::~Compiler(){
}

//Set a wall
void Compiler::setWall(const Vector2D& pos, Direction d){
  std::string tilename = "wallstd.obj";
  CGE::Matrix rot;

  short length = getLengthInfo(pos, d, &rot);
  if (length == 3)
    tilename = "wallRlLl.obj";
  else if (length == 2)
    tilename = "wallRl.obj";
  else if (length == 1)
    tilename = "wallLl.obj";

  CGE::Matrix mat(Matrix::Translation, Vector3D((float)(pos.x*8+4),0,(float)(pos.y*8+4)));
  addPiece("models/world/"+tilename, "Wall", mat*rot);
}

//is it a wall?
bool Compiler::isWall(short x, short y, Direction dir) const{
  if (isDoor(x,y,dir))
    return true;
  if (x < 0 || x >= width_ || y < 0 || y >= height_)
    return false;
  char c;
  if (dir == TOP)
    c = map_[y*3][x*5+2];
  else if (dir == RIGHT)
    c = map_[y*3+1][x*5+5];
  else if (dir == BOTTOM)
    c = map_[y*3+3][x*5+2];
  else if (dir == LEFT)
    c = map_[y*3+1][x*5];
  if (c == '|' || c == '-')
    return true;
  return false;
}

//is it a door?
bool Compiler::isDoor(short x, short y, Direction dir) const{
  if (x < 0 || x >= width_ || y < 0 || y >= height_)
    return false;
  char c;
  if (dir == TOP)
    c = map_[y*3][x*5+2];
  else if (dir == RIGHT)
    c = map_[y*3+1][x*5+5];
  else if (dir == BOTTOM)
    c = map_[y*3+3][x*5+2];
  else if (dir == LEFT)
    c = map_[y*3+1][x*5];
  if (c == 'H' || c == 'D' || c == 'S')
    return true;
  return false;
}
	
//set a door
void Compiler::setDoor(const Vector2D& pos, Direction d, short type){
  //add the wall part of the door
  std::string tilename = "doorstd.obj";
  CGE::Matrix rot;

  short length = getLengthInfo(pos, d, &rot);
  if (length == 3)
    tilename = "doorRlLl.obj";
  else if (length == 2)
    tilename = "doorRl.obj";
  else if (length == 1)
    tilename = "doorLl.obj";

  CGE::Matrix mat(Matrix::Translation, Vector3D((float)(pos.x*8+4),0,(float)(pos.y*8+4)));
  addPiece("models/world/"+tilename, "WallPart", mat*rot);

  //now add the real door
  //we want only one door (parsed two times)
  //TODO level entry/exit doors
  if (d == BOTTOM || d == LEFT)
    return;

  if (d == RIGHT)
    rot = CGE::Matrix(Matrix::Rotation, Vector3D(0,1,0), (float)(270.0/180.0*M_PI));
  else
    rot = CGE::Matrix(Matrix::Identity);

  //standard, or secret or hidden (looking like the wall, models/world/door_hidden.mtl)
  tilename = type == 0 ? "door.obj" : "door_hidden.obj";
  CGE::SceneNode* door = addPiece("models/world/"+tilename, "Door", mat*rot);
  level_.setProperty(door, "type", std::to_string(type));
}

//write the level next to the map, as JSON
bool Compiler::write(string filename){
  int idx = filename.find_last_of(".");
  filename.erase(idx);
  filename += ".json";
  level_.setTypesFile("data/objecttypes.json");
  std::string error;
  if (!level_.save(filename, &error)){
    cerr << "cannot write " << filename << ": " << error << endl;
    return false;
  }
  return true;
}

//add a field to a room
void Compiler::addRoom(const Vector2D& pos, short id){
  CGE::Matrix mat(Matrix::Translation, Vector3D((float)(pos.x*8+4),0,(float)(pos.y*8+4)));
  CGE::SceneNode* ground = addPiece("models/world/ground.obj", "Floor", mat);
  level_.setProperty(ground, "room", std::to_string(id));
  //a corridor keeps the model's floor (textures/world/floor.jpg), a room has its own
  if (id != 0){
    CGE::Material* material = roomMaterial(id);
    if (material)
      level_.assignMaterial(ground, 0, material);
  }
}

//add hero starting position
void Compiler::addStartPos(const Vector2D& pos){
  CGE::Matrix mat(Matrix::Translation, Vector3D((float)(pos.x*8+4),4,(float)(pos.y*8+4)));
  addPiece("models/world/startpos.obj", "Start", mat);
}

//add a monster
void Compiler::addMonster(const Vector2D& pos, char monster[2]){
  //resolve the monster: its code in the map is data/monsters.dat's short
  std::string code;
  code += (char)towlower(monster[0]);
  code += (char)towlower(monster[1]);
  const std::map<std::string, MonsterKind>& kinds = monsterKinds();
  auto kind = kinds.find(code);
  std::string monstername;
  int monstervalue = 0;
  if (kind != kinds.end()){
    monstername = kind->second.model;
    monstervalue = kind->second.id;
  }
  if (monstername.empty()){
    std::cerr << "unknown monster " << monster[0] << monster[1] << std::endl;
    return;
  }
  //the model's material names its skin
  CGE::Matrix mat(Matrix::Translation, Vector3D((float)(pos.x*8+4),0,(float)(pos.y*8+4)));
  CGE::SceneNode* node = addPiece("models/monsters/"+monstername+".obj", "Monster", mat);
  level_.setProperty(node, "monster", std::to_string(monstervalue));
}

//add furniture
void Compiler::addFurniture(const Vector2D& pos, char furniture[2]){
  //resolve furniture name
  std::string furniturename;
  int furniturevalue;
  short width;
  short height;
  if (towlower(furniture[0]) == 'a' && towlower(furniture[1]) == 'b'){
    furniturename = "alembic_bench";
    furniturevalue = 3000;
    width = 3;
    height = 2;
  }
  else if (towlower(furniture[0]) == 'b' && towlower(furniture[1]) == 'c'){
    furniturename = "bookcase";
    furniturevalue = 3001;
    width = 3;
    height = 1;
  }
  else if (towlower(furniture[0]) == 'c' && towlower(furniture[1]) == 'h'){
    furniturename = "chest";
    furniturevalue = 3002;
    width = 1;
    height = 1;
  }
  else if (towlower(furniture[0]) == 'c' && towlower(furniture[1]) == 'b'){
    furniturename = "cupboard";
    furniturevalue = 3003;
    width = 3;
    height = 1;
  }
  else if (towlower(furniture[0]) == 'f' && towlower(furniture[1]) == 'p'){
    furniturename = "fireplace";
    furniturevalue = 3004;
    width = 3;
    height = 1;
  }
  else if (towlower(furniture[0]) == 'r' && towlower(furniture[1]) == 'a'){
    furniturename = "rack";
    furniturevalue = 3005;
    width = 3;
    height = 2;
  }
  else if (towlower(furniture[0]) == 's' && towlower(furniture[1]) == 't'){
    furniturename = "scrying_table";
    furniturevalue = 3006;
    width = 3;
    height = 2;
  }
  else if (towlower(furniture[0]) == 't' && towlower(furniture[1]) == 'a'){
    furniturename = "table";
    furniturevalue = 3007;
    width = 3;
    height = 2;
  }
  else if (towlower(furniture[0]) == 't' && towlower(furniture[1]) == 'h'){
    furniturename = "throne";
    furniturevalue = 3008;
    width = 1;
    height = 1;
  }
  else if (towlower(furniture[0]) == 't' && towlower(furniture[1]) == 'o'){
    furniturename = "tomb";
    furniturevalue = 3009;
    width = 3;
    height = 2;
  }
  else if (towlower(furniture[0]) == 'w' && towlower(furniture[1]) == 'r'){
    furniturename = "weapons_rack";
    furniturevalue = 3010;
    width = 3;
    height = 1;
  }
  else
    return;
    //assert(false);
  //the model's material names its skin; turned as the map's letters say
  CGE::SceneNode* node = addPiece("models/furniture/"+furniturename+".obj", "Furniture", calcTrafo(pos, width, height, furniture));
  level_.setProperty(node, "furniture", std::to_string(furniturevalue));
  level_.setProperty(node, "width", std::to_string(width));
  level_.setProperty(node, "height", std::to_string(height));
}

//add overlay
void Compiler::addOverlay(const Vector2D& pos, char overlay[3]){
  std::string overlayname;
  int overlayvalue;
  short width = 1;
  short height = 1;
  if (towlower(overlay[0]) == 's' && towlower(overlay[1]) == 't'){
    overlayname = "stairs";
    overlayvalue = 4000;
    width = 2;
    height = 2;
  }
  else if (towlower(overlay[0]) == 'p' && towlower(overlay[1]) == 't'){
    overlayname = "pittrap";
    overlayvalue = 4001;
  }
  else if (towlower(overlay[0]) == 'r' && towlower(overlay[1]) == 't'){
    overlayname = "rocktrap";
    overlayvalue = 4002;
  }
  else if (towlower(overlay[0]) == 's' && towlower(overlay[1]) == 'p'){
    overlayname = "speartrap";
    overlayvalue = 4003;
  }
  else
    return;

  //the model's material names its skin; turned as the map's letters say
  CGE::SceneNode* node = addPiece("models/overlays/"+overlayname+".obj", "Overlay", calcTrafo(pos, width, height, overlay));
  level_.setProperty(node, "overlay", std::to_string(overlayvalue));
  level_.setProperty(node, "width", std::to_string(width));
  level_.setProperty(node, "height", std::to_string(height));
}


void Compiler::addScript(char ident, const Vector2D& pos){
  CGE::Matrix mat(Matrix::Translation, Vector3D((float)(pos.x * 8 + 4), 0, (float)(pos.y * 8 + 4)));
  CGE::SceneNode* node = addPiece("models/other/script.obj", "Script", mat);
  level_.setProperty(node, "letter", std::string(1, ident));
}

CGE::SceneNode* Compiler::addPiece(const std::string& model, const std::string& type, const CGE::Matrix& trafo){
  std::string error;
  CGE::SceneNode* node = level_.addModel(model, nullptr, &error);
  if (!node){
    //the board keeps the piece (the server needs it), the client draws nothing for it
    cerr << "cannot load " << model << ": " << error << endl;
    node = level_.addEmpty(type);
  }
  node->setTrafo(trafo);
  level_.setObjectType(node, type);
  return node;
}

CGE::Material* Compiler::roomMaterial(short id){
  std::string name = "room"+std::to_string(id);
  if (CGE::Material* material = level_.findMaterial(name))
    return material;
  CGE::ModelFile* ground = level_.loadModelFile("models/world/ground.obj");
  std::vector<CGE::Material*> slots;
  if (ground)
    slots = CGE::Level::getMaterialSlots(*ground);
  std::string file = "textures/world/"+name+".jpg";
  std::string error;
  std::shared_ptr<CGE::MaterialTexture> texture = level_.loadTexture(file, &error);
  if (slots.empty() || !texture){
    cerr << "no floor for room " << id << ": " << (texture ? "the ground has no material" : error) << endl;
    return nullptr;
  }
  CGE::Material* material = level_.addMaterial(name, slots[0]);
  material->setDiffuseTexture(texture);
  return material;
}

short Compiler::getLengthInfo(const Vector2D& pos, Direction d, Matrix* rot){
  bool longRight = false;
  bool longLeft = false;
  if (d == TOP){
    if (rot)
      *rot = CGE::Matrix(Matrix::Identity);
    if (!isWall(pos.x+1,pos.y, TOP) && (isWall(pos.x+1,pos.y, LEFT) || isWall(pos.x+1,pos.y-1, LEFT)))
      longRight = true;
    if (!isWall(pos.x-1,pos.y, TOP) && (isWall(pos.x-1,pos.y, RIGHT) || isWall(pos.x-1,pos.y-1, RIGHT)))
      longLeft = true;
  }
  else if (d == RIGHT){
    //std::cerr << pos.x << " " << pos.y << " " << isWall(pos.x,pos.y-1, RIGHT) << isWall(pos.x,pos.y-1, BOTTOM) << isWall(pos.x+1,pos.y-1, BOTTOM) << "\n";
    if (rot)
      *rot = CGE::Matrix(Matrix::Rotation, Vector3D(0,1,0), (float)(270.0/180.0*M_PI));
    if (!isWall(pos.x,pos.y+1, RIGHT) && (isWall(pos.x,pos.y+1, TOP) || isWall(pos.x+1,pos.y+1, TOP)))
      longRight = true;
    if (!isWall(pos.x,pos.y-1, RIGHT) && (isWall(pos.x,pos.y-1, BOTTOM) || isWall(pos.x+1,pos.y-1, BOTTOM)))
      longLeft = true;
  }
  else if (d == BOTTOM){
    if (rot)
      *rot = CGE::Matrix(Matrix::Rotation, Vector3D(0,1,0), (float)(180.0/180.0*M_PI));
    if (!isWall(pos.x-1,pos.y, BOTTOM) && (isWall(pos.x-1,pos.y+1, RIGHT) || isWall(pos.x-1,pos.y, RIGHT)))
      longRight = true;
    if (!isWall(pos.x+1,pos.y, BOTTOM) && (isWall(pos.x+1,pos.y+1, LEFT) || isWall(pos.x+1,pos.y, LEFT)))
      longLeft = true;
  }
  else if (d == LEFT){
    if (rot)
      *rot = CGE::Matrix(Matrix::Rotation, Vector3D(0,1,0), (float)(90.0/180.0*M_PI));
    if (!isWall(pos.x,pos.y-1, LEFT) && (isWall(pos.x-1,pos.y-1, BOTTOM) || isWall(pos.x,pos.y-1, BOTTOM)))
      longRight = true;
    if (!isWall(pos.x,pos.y+1, LEFT) && (isWall(pos.x-1,pos.y+1, TOP) || isWall(pos.x,pos.y+1, TOP)))
      longLeft = true;
  }

  if (longRight && longLeft)
    return 3;
  else if (longRight)
    return 2;
  else if (longLeft)
    return 1;
  else
    return 0;
}

CGE::Matrix Compiler::calcTrafo(Vector2D pos, int width, int height, char* type){
  float angle = 0;
  short xoffset = 0;
  short yoffset = 0;
  if (islower(type[0]) && islower(type[1])){ //TOP
    angle = 0;
    xoffset = width * 8 / 2;
    yoffset = height * 8 / 2;
  }
  else if (islower(type[0]) && !islower(type[1])){ //RIGHT
    angle = (float)(3.0f*M_PI / 2.0);
    //short tmp; tmp = width; width = height; height = tmp;
    xoffset = height * 8 / 2 - (height - 1) * 8;
    yoffset = width * 8 / 2;
  }
  else if (!islower(type[0]) && islower(type[1])){ //BOTTOM
    angle = (float)M_PI;
    xoffset = width * 8 / 2 - (width - 1) * 8;
    yoffset = height * 8 / 2 - (height - 1) * 8;
  }
  else if (!islower(type[0]) && !islower(type[1])){ //LEFT
    angle = (float)(M_PI / 2.0);
    //short tmp; tmp = width; width = height; height = tmp;
    xoffset = height * 8 / 2;
    yoffset = width * 8 / 2 - (width - 1) * 8;
  }
  CGE::Matrix rot(Matrix::Rotation, Vector3D(0, 1, 0), angle);
  CGE::Matrix trans(Matrix::Translation, Vector3D((float)(pos.x * 8 + xoffset), 0, (float)(pos.y * 8 + yoffset)));
  return trans*rot;
}
