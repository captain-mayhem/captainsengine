//  ==================================================================
// |                         Torchdelve                               |
// |------------------------------------------------------------------|
// |                   A turn-based dungeon crawler                   |
// |                                                                  |
// | Marco Staginski                                                  |
// |------------------------------------------------------------------|
// | File: hero.cpp                                                   |
//  ==================================================================

#include <iostream>
#include <fstream>
#include <sstream>
#include <map>
#ifdef _CLIENT_
#include "ui/console.h"
#include "widgets.h"
#include "common.h"
#include "renderer.h"
#include "layout.h"
#include "camera.h"
#include "textureManager.h"
#include "renderer/drawcontext.h"
#include "message.h"
#include "mesh/mesh.h"
#endif
#include "opcodes.h"
#include "world.h"
#include "player.h"
#include "hero.h"

using std::cout;
using std::cin;
using std::cerr;
using std::ifstream;
using std::ofstream;
using std::ostringstream;
using std::ios;

#ifdef _CLIENT_
using Gui::GuiElement;
using Gui::Button;
using Gui::DropDownButton;
#endif

extern string path;
extern string home;

//CONSTRUCTOR
Hero::Hero() : money_(0), spellClasses_(0) {
  Creature();
  diceToMove_ = true;
}

Hero::Hero(const Hero& h){
  position_ = h.position_;
  id_ = h.id_;
  active_ = h.active_;
  interpolate_ = h.interpolate_;

  name_ = string(h.name_);
  type_ = string(h.type_);
  player_ = string(h.player_);
  movement_ = h.movement_;
  attack_ = h.attack_;
  defend_ = h.defend_;
  body_ = h.body_;
  maxBody_ = h.maxBody_;
  mind_ = h.mind_;
  maxMind_ = h.maxMind_;
  bp_ = h.bp_;
  actPos_ = h.actPos_;
  positions_ = queue<Vector3D>(h.positions_);
	lookAt_ = h.lookAt_;
	xRot_ = h.xRot_;
  items_ = Inventory(h.items_);
  sleeping_ = h.sleeping_;
  diceToMove_ = h.diceToMove_;
  
  money_ = h.money_;
  spellClasses_ = h.spellClasses_;

}

//DESTRUCTOR
Hero::~Hero(){
}

// Constructor that inits all values
Hero::Hero(const string& player, const string& name, const string& type, const char body, const char mind, const char attack, const char defend, const int money, const char movement, const short id, const Vector2D& position, short spellClasses){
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
  money_ = money;
  movement_ = movement;
  sleeping_ = false;
  spellClasses_ = spellClasses_;

  diceToMove_ = true;
}

//create a hero
void Hero::Create(const string& path, const vector<Hero>& heros, const string& playerName){
#ifdef _CLIENT_
  //write available heros to the console
  ostringstream tmp;
  for (unsigned i = 0; i < heros.size(); i++){
    Hero heroe = heros[i];
    tmp << i << ": " << heroe.getType();
    tmp << " - Health: " << heroe.getBody();
    tmp << ", Attack: " << heroe.getAttack();
    tmp << ", Defence: " << heroe.getDefence();
    tmp << ", Will: " << heroe.getMind();
    tmp << ", Movement dice: " << heroe.getMovement();
    tmp << ", Spell classes: " << heroe.getSpellClasses();
    tmp << "\n";
  }
  tmp << "Choose your character class: ";
  consol << tmp;
  //set the create function
  void (*p)(const string&, int, void*);
  p = &Message::special;
  consol.setSpecialFunc(p, CREATE, NULL); 
#endif
}

//create a hero from gui
void Hero::createFromGui(Gui::GuiElement*){
#ifdef _CLIENT_
  const vector<Hero>& heros = msg.getHeros();
  //write available heros to the gui
  Gui::DropDownButton* cls = dynamic_cast<Gui::DropDownButton*>(widgets.get("class"));
  ostringstream tmp;
  Hero heroe;
  for (unsigned i = 0; i < heros.size(); i++){
    heroe = heros[i];
    if (cls->getText() == heroe.getType())
      break;
  }
  tmp << "Health: " << heroe.getBody();
  tmp << ", Attack: " << heroe.getAttack();
  tmp << ", Defence: " << heroe.getDefence();
  tmp << ", Will: " << heroe.getMind();
  tmp << ", Movement dice: " << heroe.getMovement();
  //tmp << ", Spell types: " << heroe.getSpellClasses();
  
  CGE::ScreenText* fnt = CGE::Engine::instance()->getScreenText(1);
  fnt->deleteText(1);
  fnt->setId(1);
  fnt->setColor(1,1,1);
  fnt->print(Layout::dialogX(120), Layout::dialogY(570), tmp.str().c_str(), 1, (float)HUGE_VAL);

  if (heroe.getSpellClasses() > 0){
    fnt->setId(1);
    fnt->print(Layout::dialogX(120), Layout::dialogY(530), "Spells:", 1, (float)HUGE_VAL);
  }

  while (GuiElement* but = widgets.get("spell")){
    widgets.remove(but->getName());
  }

  //read spell classes
  vector<string> spellClasses;
  ifstream in("data/spellClasses.dat");
  if (in){
    string tmp;
    while (in >> tmp){
      spellClasses.push_back(tmp);
    }
    in.close();
  }

  Vector2D pos = Layout::dialog(120, 490);
  for (int i = 0; i < heroe.getSpellClasses(); i++){
    Gui::DropDownButton* spell = new Gui::DropDownButton();
    spell->setPosition(pos);
    spell->setName("spell");
    for (unsigned i = 0; i < spellClasses.size(); i++){
      if (i == 0)
        spell->setText(spellClasses[i]);
      spell->addEntry(spellClasses[i]);
    }
    widgets.add(spell);
    pos.x += 190;
  }
#endif
}


//write hero to disk
void Hero::write(const string& p) const{
  ofstream out(p.c_str(), ios::binary);

  float version = (float)VERSION;
  out.write((char*)&version, sizeof(version));

  short length = player_.length();
  out.write((char*)&length, sizeof(length));
  out.write(player_.c_str(), length);

  length = name_.length();
  out.write((char*)&length, sizeof(length));
  out.write(name_.c_str(), length);

  length = type_.length();
  out.write((char*)&length, sizeof(length));
  out.write(type_.c_str(), length);

  out.write(&attack_, sizeof(attack_));
  out.write(&defend_, sizeof(defend_));
  out.write(&maxBody_, sizeof(maxBody_));
  out.write(&maxMind_, sizeof(maxMind_));
  out.write((char*)&money_, sizeof(money_));
  out.write(&movement_, sizeof(movement_));

  out.write((char*)&id_, sizeof(id_));
  out.write((char*)&spellClasses_, sizeof(spellClasses_));

  items_.write(out);
  
  out.close();
}

//makes a string out of all creature values
const string Hero::data(short posIdx){
  string data = player_+" "+name_+" "+type_;
  data += " "+std::to_string(body_)+" "+std::to_string(mind_)+" "+std::to_string(attack_);
  data += " "+std::to_string(defend_);
  data += " "+std::to_string(position_.x)+" "+std::to_string(position_.y)+" "+std::to_string(id_);
  data += " "+std::to_string(posIdx);
  data += " "+std::to_string(movement_);
  data += " "+std::to_string(money_);
  data += " "+items_.toString();
  data += " "+std::to_string(spellClasses_);
  return data;
}


bool Hero::load(const string& filename){
  float version = 0;
  ifstream in(filename.c_str(), ios::binary);

  in.read((char*)&version, sizeof(version));
  if (version < VERSION-0.01 || version > VERSION+0.01){
    in.close();
    return false;
  }

  short length;
  char buffer[256];
  
  in.read((char*)&length, sizeof(length));
  in.read(buffer, length);
  buffer[length] = '\0';
  string player = string(buffer);
  
  in.read((char*)&length, sizeof(length));
  in.read(buffer, length);
  buffer[length] = '\0';
  string name = string(buffer);
  
  in.read((char*)&length, sizeof(length));
  in.read(buffer, length);
  buffer[length] = '\0';
  string type = string(buffer);
  
  in.read(&attack_, sizeof(attack_));
  in.read(&defend_, sizeof(defend_));
  in.read(&maxBody_, sizeof(maxBody_));
  body_ = maxBody_;
  in.read(&maxMind_, sizeof(maxMind_));
  mind_ = maxMind_;
  in.read((char*)&money_, sizeof(money_));
  in.read(&movement_, sizeof(movement_));

  in.read((char*)&id_, sizeof(id_));
  in.read((char*)&spellClasses_, sizeof(spellClasses_));
  
  items_.read(in);
  
  in.close();

  setPlayer(player);
  setName(name);
  setType(type);

  return true;
}


void Hero::render() const {
#ifdef _CLIENT_
  CGE::Gfx::DrawContext& ctx = *CGE::Engine::instance()->getDrawContext();
  ctx.setTexture(TextureManager::instance()->heroTex[id_].get());
  Creature::render();
  ctx.setTexture(nullptr);
#endif
}


void Hero::render2D() const {
#ifdef _CLIENT_
  CGE::Gfx::DrawContext& ctx = *CGE::Engine::instance()->getDrawContext();
  ctx.setTexture(TextureManager::instance()->heroTex[id_].get());
  Creature::render2D();
  ctx.setTexture(nullptr);
#endif
}


//! let the hero win the game
void Hero::win(){
  //restore spells
  items_.restoreSpells(spellClasses_);
  //delete used items
  items_.compactify();
  //restore body and mind
  body_ = maxBody_;
  mind_ = maxMind_;
  //deactivate and save hero
  active_ = false;
  wrld.removeObject(position_);
  //string filename = path+"/data/"+player_+name_+".sav";
  string filename = home+player_+name_+".sav";
  write(filename);
}

namespace{
//! the character classes whose model isn't named after them
std::map<string, string>& modelNames(){
  static std::map<string, string> names;
  return names;
}
}

void Hero::setModelName(const string& type, const string& model){
  modelNames()[type] = model;
}

void Hero::createModel(){
#ifdef _CLIENT_
  CGE::Mesh* mesh = new CGE::Mesh();
  auto named = modelNames().find(type_);
  string model = named != modelNames().end() ? named->second : toLower(type_);
  //e.g. a saved hero of a class the game doesn't have: no model
  if (!mesh->loadFromFile("models/heros/"+model+".obj")){
    std::cerr << "no model models/heros/" << model << ".obj for the hero " << name_ << std::endl;
    delete mesh;
    model_ = nullptr;
    return;
  }
  mesh->buildBuffers(*CGE::Engine::instance()->getRenderDevice());
  model_ = new CGE::Model(mesh);
  //model_->assignTexture
#endif
}