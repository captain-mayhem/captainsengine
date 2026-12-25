//  ==================================================================
// |                         Torchdelve                               |
// |------------------------------------------------------------------|
// |                   A turn-based dungeon crawler                   |
// |                                                                  |
// | Stefan Ruff                                                      |
// | sisnruff@stud.informatik.uni-erlangen.de                         |
// |------------------------------------------------------------------|
// | File: hero.cpp                                                   |
//  ==================================================================

#include <iostream>
#include <fstream>
#include <sstream>
#ifdef _CLIENT_
#include "ui/console.h"
#include "common.h"
#include "renderer.h"
#include "camera.h"
#include "textureManager.h"
#include "renderer/drawcontext.h"
#endif
#include "opcodes.h"
#include "world.h"
#include "player.h"
#include "monster.h"

using std::cout;
using std::cin;
using std::cerr;
using std::ifstream;
using std::ofstream;
using std::ostringstream;
using std::ios;


//CONSTRUCTOR
Monster::Monster() : canMove_(false){
  Creature();
  diceToMove_ = false;
}

Monster::Monster(const Monster& m){
  position_ = m.position_;
  id_ = m.id_;
  active_ = m.active_;
  interpolate_ = m.interpolate_;

  name_ = string(m.name_);
  type_ = string(m.type_);
  player_ = string(m.player_);
  movement_ = m.movement_;
  attack_ = m.attack_;
  defend_ = m.defend_;
  body_ = m.body_;
  maxBody_ = m.maxBody_;
  mind_ = m.mind_;
  maxMind_ = m.maxMind_;
  bp_ = m.bp_;
  actPos_ = m.actPos_;
  positions_ = queue<Vector3D>(m.positions_);
	lookAt_ = m.lookAt_;
	xRot_ = m.xRot_;
  items_ = Inventory(m.items_);
  sleeping_ = m.sleeping_;
  diceToMove_ = m.diceToMove_;
  
  canMove_ = m.canMove_;
	brev_ = string(m.brev_);
  modelName_ = m.modelName_;
}

//DESTRUCTOR
Monster::~Monster(){
}

// Constructor that inits all values
Monster::Monster(const string& player, const string& name, const string& type, 
								 const char body, const char mind, const char attack, 
								 const char defend, const char movement, const short id, 
								 const Vector2D& position){
  player_ = player;
  name_ = name;
  type_ = type;
  body_ = body;
  maxBody_ = body;
  mind_ = mind;
  maxMind_ = mind;
  attack_ = attack;
  defend_ = defend;
  id_ = id;
  position_ = position;
  movement_ = movement;
	canMove_ = false;
  sleeping_ = false;
}

void Monster::render() const {
#ifdef _CLIENT_
  CGE::Gfx::DrawContext& ctx = *CGE::Engine::instance()->getDrawContext();
  ctx.setTexture(TextureManager::instance()->monsterTex[id_-2000].get());
  Creature::render();
  ctx.setTexture(nullptr);
#endif
}

void Monster::render2D() const {
#ifdef _CLIENT_
  CGE::Gfx::DrawContext& ctx = *CGE::Engine::instance()->getDrawContext();
  ctx.setTexture(TextureManager::instance()->monsterTex[id_-2000].get());
  Creature::render2D();
  ctx.setTexture(nullptr);
#endif
}
