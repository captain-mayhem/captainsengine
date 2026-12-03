//  ==================================================================
// |                         Torchdelve                               |
// |------------------------------------------------------------------|
// |                   A turn-based dungeon crawler                   |
// |                                                                  |
// | Marco Staginski                                                  |
// |------------------------------------------------------------------|
// | File: umbrathai.cpp                                              |
//  ==================================================================

#include <chrono>
#include <deque>
#include <iostream>
#include <sstream>
#include <thread>

#include "../TDClient/common.h"
#include "../TDClient/opcodes.h"
#include "../TDClient/socketexception.h"
#include "../TDClient/world.h"
#include "admin.h"
#include "gamestate.h"
#include "message.h"
#include "umbrathai.h"

using std::string;
using std::vector;
using CGE::Vector2D;

namespace {

//! a step in each Direction (TOP, RIGHT, BOTTOM, LEFT)
const Vector2D kStep[4] = {Vector2D(0,-1), Vector2D(1,0), Vector2D(0,1), Vector2D(-1,0)};
//! the message that walks a step in each Direction
const int kWalk[4] = {UP_DIR, RIGHT_DIR, DOWN_DIR, LEFT_DIR};
//! how long the AI waits for a hero to defend before it ends the turn anyway
const int kDefendTimeoutMs = 60000;

void sleepMs(int ms){
  std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

bool inside(const Vector2D& p){
  Vector2D size = wrld.getMapSize();
  return p.x >= 0 && p.y >= 0 && p.x < size.x && p.y < size.y;
}

//! if a creature can step from p in direction d: no wall and no closed door on either side
bool canStep(const Vector2D& p, int d){
  Vector2D n = p + kStep[d];
  if (!inside(n))
    return false;
  return !wrld.isWall(p.x, p.y, (Direction)d, false) && !wrld.isWall(n.x, n.y, (Direction)((d+2)%4), false);
}

//! if the monster may walk over the field
/*! Fields with a script are left alone: traps and the quests' events are the heroes'. */
bool passable(const Vector2D& p, const Monster* self){
  Field& f = wrld.getField(p);
  if (f.script != NULL)
    return false;
  if (f.overlay && f.overlay->getStatus() && !f.overlay->isWalkable())
    return false;
  GameObject* o = f.object;
  if (o == NULL || o == self)
    return true;
  //monsters pass each other, but can't stop on each other
  return dynamic_cast<Monster*>(o) != NULL;
}

//! if the monster may end its move on the field
bool restable(const Vector2D& p, const Monster* self){
  if (!passable(p, self))
    return false;
  GameObject* o = wrld.getField(p).object;
  return o == NULL || o == self;
}

//! the living hero on the field, or NULL
Hero* heroAt(const Vector2D& p){
  Hero* h = dynamic_cast<Hero*>(wrld.getObject(p));
  if (h && h->getStatus() && h->getBody() > 0)
    return h;
  return NULL;
}

//! if hero a is the better target: the one that dies sooner
bool betterTarget(const Hero* a, const Hero* b){
  if (b == NULL)
    return true;
  if (a->getBody() != b->getBody())
    return a->getBody() < b->getBody();
  return a->getDefence() < b->getDefence();
}

}

const char* const UmbrathAI::kName = "Umbrath";

AISocket::AISocket() : ServerSocket(Unconnected()){
}

const ServerSocket& AISocket::operator<<(const string& s) const{
  {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push_back(s);
  }
  cond_.notify_one();
  return *this;
}

void AISocket::next(string& s){
  std::unique_lock<std::mutex> lock(mutex_);
  cond_.wait(lock, [this]{return !queue_.empty();});
  s = std::move(queue_.front());
  queue_.pop_front();
}

UmbrathAI& UmbrathAI::instance(){
  //never deleted: its thread runs until the server ends
  static UmbrathAI* ai = new UmbrathAI();
  return *ai;
}

UmbrathAI::UmbrathAI(){
  globl.addAI(&socket_, kName);
  std::thread(&UmbrathAI::run, this).detach();
}

void UmbrathAI::run(){
  while (true){
    string message;
    socket_.next(message);
    std::istringstream in(message);
    int opcode = 0;
    if (!(in >> opcode))
      continue;
    vector<string> args;
    string arg;
    while (in >> arg)
      args.push_back(arg);
    switch (opcode){
      case TURN:
        if (!args.empty())
          playTurn(args[0]);
        break;
      case ATTACK:
        defend(args);
        break;
      default:
        //the rest is what the clients show; the AI reads the world itself
        break;
    }
  }
}

void UmbrathAI::send(const string& cmd){
  try{
    msg.process(&socket_, cmd);
  }
  catch (SocketException& e){
    std::cout << e.description() << std::endl;
  }
}

bool UmbrathAI::onTurn() const{
  return wrld.isLoaded() && game.isActivePlayer(&socket_);
}

Vector2D UmbrathAI::bestTarget(const Monster* self, const Vector2D& pos){
  (void)self;
  Hero* best = NULL;
  Vector2D target(-1,-1);
  for (int d = 0; d < 4; ++d){
    if (!canStep(pos, d))
      continue;
    Vector2D n = pos + kStep[d];
    Hero* h = heroAt(n);
    if (h && wrld.isVisible(pos, n) && betterTarget(h, best)){
      best = h;
      target = n;
    }
  }
  return target;
}

UmbrathAI::Plan UmbrathAI::plan(Monster* self, int moves){
  Plan result;
  Vector2D size = wrld.getMapSize();
  const int width = size.x;
  auto index = [width](const Vector2D& p){return p.y*width + p.x;};
  const Vector2D start = self->getPosition();

  //the fields the monster reaches this turn, and the step that reaches them
  vector<int> steps(size.x*size.y, -1);
  vector<int> via(size.x*size.y, -1);
  vector<Vector2D> reached;
  std::deque<Vector2D> queue;
  steps[index(start)] = 0;
  queue.push_back(start);
  while (!queue.empty()){
    Vector2D p = queue.front();
    queue.pop_front();
    reached.push_back(p);
    if (steps[index(p)] >= moves)
      continue;
    for (int d = 0; d < 4; ++d){
      if (!canStep(p, d))
        continue;
      Vector2D n = p + kStep[d];
      if (steps[index(n)] != -1 || !passable(n, self))
        continue;
      steps[index(n)] = steps[index(p)] + 1;
      via[index(n)] = d;
      queue.push_back(n);
    }
  }

  //the field to end on: first the one with the best hero to attack, the nearer the better
  Vector2D end = start;
  Hero* bestHero = NULL;
  for (const Vector2D& p : reached){
    if (p != start && !restable(p, self))
      continue;
    Vector2D t = bestTarget(self, p);
    if (t.x < 0)
      continue;
    Hero* h = heroAt(t);
    if (bestHero == NULL || betterTarget(h, bestHero) ||
        (!betterTarget(bestHero, h) && steps[index(p)] < steps[index(end)])){
      bestHero = h;
      end = p;
      result.target = t;
    }
  }

  //no hero in reach: as near as possible to a field from which one can be attacked
  if (bestHero == NULL){
    vector<int> dist(size.x*size.y, -1);
    for (int i = 0; i < wrld.getHeroSize(); ++i){
      if (wrld.getStarts()[i] != Vector2D(-1,-1))
        continue;
      Vector2D h = wrld.getHeros()[i].getPosition();
      if (!inside(h) || heroAt(h) == NULL)
        continue;
      for (int d = 0; d < 4; ++d){
        if (!canStep(h, d))
          continue;
        Vector2D n = h + kStep[d];
        if (dist[index(n)] == -1 && passable(n, self)){
          dist[index(n)] = 0;
          queue.push_back(n);
        }
      }
    }
    while (!queue.empty()){
      Vector2D p = queue.front();
      queue.pop_front();
      for (int d = 0; d < 4; ++d){
        if (!canStep(p, d))
          continue;
        Vector2D n = p + kStep[d];
        if (dist[index(n)] != -1 || !passable(n, self))
          continue;
        dist[index(n)] = dist[index(p)] + 1;
        queue.push_back(n);
      }
    }
    for (const Vector2D& p : reached){
      int dp = dist[index(p)];
      if (dp == -1 || (p != start && !restable(p, self)))
        continue;
      int de = dist[index(end)];
      if (de == -1 || dp < de || (dp == de && steps[index(p)] < steps[index(end)]))
        end = p;
    }
  }

  //the way back from the end
  for (Vector2D p = end; p != start; ){
    int d = via[index(p)];
    result.steps.insert(result.steps.begin(), d);
    p = p - kStep[d];
  }
  return result;
}

void UmbrathAI::playTurn(const string& name){
  //a moment for the players to see whose turn it is
  sleepMs(800);
  if (!onTurn())
    return;
  Monster* self = dynamic_cast<Monster*>(msg.getCreature());
  if (self == NULL || self->getName() != name){
    send(std::to_string(END)+" turn");
    return;
  }

  send(std::to_string(MOVE));
  Plan todo = plan(self, game.getMovement());
  for (int d : todo.steps){
    sleepMs(350);
    if (!onTurn())
      return;
    send(std::to_string(kWalk[d]));
  }

  if (todo.target.x >= 0 && heroAt(todo.target)){
    sleepMs(500);
    if (!onTurn())
      return;
    send(std::to_string(ATTACK)+" "+std::to_string(todo.target.x)+" "+std::to_string(todo.target.y));
    //the hero rolls the defence; unblocked hits count when the turn ends
    for (int waited = 0; game.getPendingDamage() != 0 && waited < kDefendTimeoutMs && onTurn(); waited += 100)
      sleepMs(100);
  }

  sleepMs(500);
  if (onTurn())
    send(std::to_string(END)+" turn");
}

void UmbrathAI::defend(const vector<string>& args){
  //x y number-of-dice die...
  int hits = 0;
  for (unsigned i = 3; i < args.size(); ++i){
    if (args[i] == "Blade")
      ++hits;
  }
  if (hits == 0)
    return;
  //at once: the attacker's turn may end soon
  send(std::to_string(DEFEND)+" "+std::to_string(hits));
}
