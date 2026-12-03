//  ==================================================================
// |                         Torchdelve                               |
// |------------------------------------------------------------------|
// |                   A turn-based dungeon crawler                   |
// |                                                                  |
// | Marco Staginski                                                  |
// |------------------------------------------------------------------|
// | File: umbrathai.h                                                |
//  ==================================================================

#ifndef UMBRATHAI_H
#define UMBRATHAI_H

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "math/vector.h"
#include "serversocket.h"

class Monster;
class Hero;

//! The socket of a player that the server plays itself
/*! What the server sends to the player waits here for the player's thread
 *  instead of going over the network.
 */
class AISocket : public ServerSocket {
public:
  //! Constructor
  AISocket();
  //! queues a message for the player
  const ServerSocket& operator<<(const std::string& s) const override;
  //! waits for the next message
  void next(std::string& s);
private:
  //! guards the queue
  mutable std::mutex mutex_;
  //! wakes the player's thread
  mutable std::condition_variable cond_;
  //! the messages not yet read
  mutable std::deque<std::string> queue_;
};

//! Umbrath played by the computer
/*! It is a player of the server, with its own thread, that sends the same
 *  messages as a client. On a monster's turn it walks the monster to the field
 *  from which it can attack the weakest hero it reaches, or as near to the
 *  heroes as it gets, attacks, and waits for the hero to defend before it ends
 *  the turn. When a hero attacks a monster, it defends.
 */
class UmbrathAI {
public:
  //! the name of the player
  static const char* const kName;
  //! the computer's Umbrath, made on the first call
  static UmbrathAI& instance();
  //! the socket of the player
  inline ServerSocket* getSocket() {return &socket_;}

  //! what a monster does in its turn
  struct Plan{
    //! the steps (TOP, RIGHT, BOTTOM, LEFT) to the field the monster ends on
    std::vector<int> steps;
    //! the hero to attack from there; (-1,-1) for none
    CGE::Vector2D target = CGE::Vector2D(-1,-1);
  };
  //! plans the turn of a monster that may walk moves fields
  static Plan plan(Monster* self, int moves);
  //! the hero the monster can attack from pos, the best one; (-1,-1) for none
  static CGE::Vector2D bestTarget(const Monster* self, const CGE::Vector2D& pos);

private:
  //! Constructor
  UmbrathAI();
  //! the player's thread: reads what the server sends and answers it
  void run();
  //! plays the turn of the monster on turn
  void playTurn(const std::string& name);
  //! answers an attack on a monster
  void defend(const std::vector<std::string>& args);
  //! sends a command to the server, as a client would
  void send(const std::string& cmd);
  //! if the turn is still the monster's: the game goes on and it's Umbrath's turn
  bool onTurn() const;

  //! the socket
  AISocket socket_;
};

#endif
