#include "sounds.h"

#include <algorithm>
#include <cmath>

#include "../audio/audio.h"
#include "../audio/audiodecoder.h"
#include "../audio/audioplayer.h"
#include "../audio/soundsource.h"
#include "../platform/assets.h"
#include "../renderer/level.h"
#include "../renderer/scenenode.h"
#include "../system/engine.h"

namespace CGE{

GameSounds::GameSounds() : mLevel(nullptr), mAudio(nullptr){
}

GameSounds::~GameSounds(){
}

Audio* GameSounds::audio() const{
  Engine* engine = Engine::instance();
  Audio* audio = mAudio ? mAudio : engine ? engine->getAudio() : nullptr;
  return audio && audio->isOpen() ? audio : nullptr;
}

const GameSounds::Sound* GameSounds::find(const SceneNode* node) const{
  auto found = mSounds.find(node);
  return found == mSounds.end() ? nullptr : &found->second;
}

GameSounds::Sound* GameSounds::find(const SceneNode* node){
  auto found = mSounds.find(node);
  return found == mSounds.end() ? nullptr : &found->second;
}

SoundSource* GameSounds::getSource(const SceneNode* node){
  return find(node) ? &mLevel->getInfo(node)->sound : nullptr;
}

void GameSounds::start(Level& level){
  stop();
  mLevel = &level;
  for (SceneNode* node : level.getChildren(nullptr))
    add(node);
}

void GameSounds::stop(){
  mFinished.clear();
  mSounds.clear();
  mLevel = nullptr;
}

//! the level nodes with a sound, from node down
void GameSounds::collect(SceneNode* node, std::vector<SceneNode*>& nodes) const{
  const Level::NodeInfo* info = mLevel->getInfo(node);
  if (!info)
    return;
  if (!info->sound.file.empty())
    nodes.push_back(node);
  for (SceneNode* child : mLevel->getChildren(node))
    collect(child, nodes);
}

void GameSounds::add(SceneNode* node){
  if (!mLevel)
    return;
  std::vector<SceneNode*> nodes;
  collect(node, nodes);
  //all are read before the first one starts
  for (SceneNode* n : nodes)
    read(n, mSounds[n]);
  for (SceneNode* n : nodes){
    if (getSource(n)->autoplay)
      play(n);
  }
}

void GameSounds::remove(SceneNode* node){
  for (auto it = mSounds.begin(); it != mSounds.end();){
    const SceneNode* n = it->first;
    while (n && n != node)
      n = n->getParent();
    if (n){
      mFinished.erase(std::remove(mFinished.begin(), mFinished.end(), it->first), mFinished.end());
      it = mSounds.erase(it);
    }
    else
      ++it;
  }
}

bool GameSounds::read(SceneNode* node, Sound& sound){
  sound = Sound();
  const SoundSource& source = mLevel->getInfo(node)->sound;
  if (source.file.empty())
    return true;
  std::vector<uint8_t> data;
  std::unique_ptr<AudioDecoder> decoder;
  if (Assets::load(source.file, data))
    decoder = AudioDecoder::open(data);
  if (!decoder){
    if (mWarn)
      mWarn("the sound of \""+node->getName()+"\", "+source.file+", can't be read");
    return false;
  }
  sound.length = decoder->getSampleRate() > 0 ? (double)decoder->getLength()/decoder->getSampleRate() : 0;
  if (Audio* out = audio())
    sound.player = out->createPlayer(std::move(data), source.group);
  return true;
}

void GameSounds::play(SceneNode* node, double from){
  Sound* sound = find(node);
  if (!sound)
    return;
  const SoundSource& source = *getSource(node);
  sound->playing = true;
  sound->paused = false;
  sound->position = (std::max)(from, 0.0);
  if (source.loop && sound->length > 0)
    sound->position = std::fmod(sound->position, sound->length);
  if (!sound->player)
    return;
  place(node, *sound, getListener());
  sound->player->stop();
  if (sound->position > 0)
    sound->player->seek(sound->position);
  sound->player->play(source.loop);
}

void GameSounds::stop(SceneNode* node){
  Sound* sound = find(node);
  if (!sound)
    return;
  sound->playing = false;
  sound->paused = false;
  sound->position = 0;
  if (sound->player)
    sound->player->stop();
}

bool GameSounds::isPlaying(const SceneNode* node) const{
  const Sound* sound = find(node);
  return sound && sound->playing;
}

void GameSounds::setPaused(SceneNode* node, bool paused){
  Sound* sound = find(node);
  if (!sound || sound->paused == paused)
    return;
  sound->paused = paused;
  if (!sound->player || !sound->playing)
    return;
  if (paused)
    sound->player->pause();
  else
    sound->player->play(getSource(node)->loop);
}

bool GameSounds::isPaused(const SceneNode* node) const{
  const Sound* sound = find(node);
  return sound && sound->paused;
}

double GameSounds::getPosition(const SceneNode* node) const{
  const Sound* sound = find(node);
  return sound && sound->playing ? sound->position : 0;
}

void GameSounds::seek(SceneNode* node, double seconds){
  Sound* sound = find(node);
  if (!sound || !sound->playing)
    return;
  sound->position = (std::max)(seconds, 0.0);
  if (sound->player)
    sound->player->seek(sound->position);
}

bool GameSounds::setFile(SceneNode* node, const std::string& file){
  Sound* sound = find(node);
  if (!sound)
    return false;
  getSource(node)->file = file;
  return read(node, *sound);
}

void GameSounds::advance(double dt){
  mFinished.clear();
  if (!mLevel)
    return;
  //in the level's order, not that of their addresses: the scripts see it
  std::vector<SceneNode*> nodes;
  for (SceneNode* node : mLevel->getChildren(nullptr))
    collect(node, nodes);
  for (SceneNode* node : nodes){
    Sound* sound = find(node);
    if (!sound || !sound->playing || sound->paused)
      continue;
    const SoundSource& source = *getSource(node);
    sound->position += dt*(std::max)(source.pitch, 0.01f);
    if (source.loop){
      if (sound->length > 0)
        sound->position = std::fmod(sound->position, sound->length);
      continue;
    }
    //a file that doesn't tell its length ends when it has been heard
    bool ended = sound->length > 0 ? sound->position >= sound->length : !sound->player || !sound->player->isPlaying();
    if (!ended)
      continue;
    sound->playing = false;
    mFinished.push_back(node);
  }
}

Matrix GameSounds::getListener() const{
  const SceneNode* camera = mLevel->getStartCamera();
  //without one, where Game draws it from
  return camera ? camera->getWorldTrafo() : Matrix(Matrix::Translation, Vec3f(0, 5, 10));
}

void GameSounds::place(const SceneNode* node, Sound& sound, const Matrix& listener){
  const SoundSource& source = mLevel->getInfo(node)->sound;
  sound.player->setPitch(source.pitch);
  if (!source.spatial){
    sound.player->setVolume(SoundSource::gainOf(source.volumeDb));
    return;
  }
  //without the camera's scale
  Vec3f offset = node->getWorldTrafo().getTranslation()-listener.getTranslation();
  const float* m = listener.getData();
  auto along = [&](int axis){
    Vec3f direction(m[axis*4], m[axis*4+1], m[axis*4+2]);
    float length = direction.length();
    return length > 0 ? (offset.x*direction.x+offset.y*direction.y+offset.z*direction.z)/length : 0;
  };
  SoundSource::Mix mix = source.getMix(Vec3f(along(0), along(1), along(2)));
  sound.player->setStereo(mix.left, mix.right, mix.highs, source.filterCutoff);
}

void GameSounds::update(){
  if (!mLevel || mSounds.empty())
    return;
  Matrix listener = getListener();
  for (auto& entry : mSounds){
    if (entry.second.player && entry.second.playing)
      place(entry.first, entry.second, listener);
  }
}

}
