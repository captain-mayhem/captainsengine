#ifndef CGE_GAME_SOUNDS_H
#define CGE_GAME_SOUNDS_H

#include <cge_export.h>

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../math/matrix.h"

namespace CGE{

class Audio;
class AudioPlayer;
class Level;
class SceneNode;
struct SoundSource;

//! The sounds of a running game's level: those of its nodes (Level::NodeInfo::sound)
/*! A node's sound plays once at a time. In space, it is heard from the
    level's start camera, and both may move. The settings are the node's
    SoundSource, which may change while it plays.

    The sounds run by the game's time (advance), not by the output's: a game
    that is run faster, or without an output device, sees the same sound
    play and end at the same time. What is heard runs by itself from play on.

    The functions that take a node do nothing (or return nothing) if it has
    no sound. */
class CGE_API GameSounds{
public:
  GameSounds();
  ~GameSounds();
  GameSounds(const GameSounds&) = delete;
  GameSounds& operator=(const GameSounds&) = delete;

  //! told what is wrong with a level's sounds, e.g. a file that can't be read
  void setWarnings(const std::function<void(const std::string&)>& warn) {mWarn = warn;}
  //! the audio that plays them, which must stay as long as they do; nullptr (the default): the engine's, if it has one
  void setAudio(Audio* audio) {mAudio = audio;}

  //! reads the sounds of a level, which stays until stop, and starts those with autoplay
  void start(Level& level);
  void stop();
  //! after a node was added to the level, with what is below it
  void add(SceneNode* node);
  //! before a node goes, with what is below it
  void remove(SceneNode* node);

  //! the time goes on by dt seconds: sounds end
  void advance(double dt);
  //! the sounds that ended by themselves in the last advance
  const std::vector<SceneNode*>& getFinished() const {return mFinished;}
  //! what is heard follows the nodes, the camera and the settings
  void update();

  //! the node's settings; nullptr without a sound
  SoundSource* getSource(const SceneNode* node);
  //! plays it from a time in seconds, from there again if it plays
  void play(SceneNode* node, double from = 0);
  void stop(SceneNode* node);
  //! is it playing, also while it is paused
  bool isPlaying(const SceneNode* node) const;
  void setPaused(SceneNode* node, bool paused);
  bool isPaused(const SceneNode* node) const;
  //! where it is, in seconds; 0 when it doesn't play
  double getPosition(const SceneNode* node) const;
  void seek(SceneNode* node, double seconds);
  //! takes another file (an asset; empty: none), which stops it; false if it can't be read
  bool setFile(SceneNode* node, const std::string& file);

private:
  struct Sound{
    std::unique_ptr<AudioPlayer> player;
    double length = 0;
    double position = 0;
    bool playing = false;
    bool paused = false;
  };
  Audio* audio() const;
  void collect(SceneNode* node, std::vector<SceneNode*>& nodes) const;
  bool read(SceneNode* node, Sound& sound);
  //! listener: the camera's place in the world
  void place(const SceneNode* node, Sound& sound, const Matrix& listener);
  Matrix getListener() const;
  const Sound* find(const SceneNode* node) const;
  Sound* find(const SceneNode* node);

  Level* mLevel;
  Audio* mAudio;
  std::map<const SceneNode*, Sound> mSounds;
  std::vector<SceneNode*> mFinished;
  std::function<void(const std::string&)> mWarn;
};

}

#endif
