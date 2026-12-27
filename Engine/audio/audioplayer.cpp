#include "audioplayer.h"
#include "audio_internal.h"

#include <algorithm>
#include <cmath>

using namespace CGE;

namespace{

//! the sides' gains, and a high shelf (the Audio EQ Cookbook's, Q 1)
void processStereo(ma_node* node, const float** in, ma_uint32* inCount, float** out, ma_uint32* outCount){
  StereoNode& stereo = *(StereoNode*)node;
  const ma_uint32 frames = (std::min)(*inCount, *outCount);
  const float target[2] = {stereo.left, stereo.right};
  if (!stereo.started){
    stereo.started = true;
    stereo.reached[0] = target[0];
    stereo.reached[1] = target[1];
  }
  const float g = std::sqrt((std::max)(stereo.highs.load(), 1e-6f));
  const float w = 2*3.14159265f*(std::min)(stereo.cutoff.load(), stereo.rate*0.49f)/stereo.rate;
  const float c = std::cos(w);
  const float s = std::sqrt(g)*std::sin(w);
  const float a0 = (g+1)-(g-1)*c+s;
  const float b0 = g*((g+1)+(g-1)*c+s)/a0;
  const float b1 = -2*g*((g-1)+(g+1)*c)/a0;
  const float b2 = g*((g+1)+(g-1)*c-s)/a0;
  const float a1 = 2*((g-1)-(g+1)*c)/a0;
  const float a2 = ((g+1)-(g-1)*c-s)/a0;
  for (int side = 0; side < 2; ++side){
    float* x = stereo.x[side];
    float* y = stereo.y[side];
    const float from = stereo.reached[side];
    const float step = frames > 0 ? (target[side]-from)/frames : 0;
    for (ma_uint32 f = 0; f < frames; ++f){
      float sample = in[0][2*f+side];
      float filtered = b0*sample+b1*x[0]+b2*x[1]-a1*y[0]-a2*y[1];
      x[1] = x[0];
      x[0] = sample;
      y[1] = y[0];
      //what fades out ends: numbers near 0 are slow
      y[0] = std::fabs(filtered) < 1e-15f ? 0 : filtered;
      out[0][2*f+side] = y[0]*(from+step*(f+1));
    }
    stereo.reached[side] = target[side];
  }
  *inCount = frames;
  *outCount = frames;
}

ma_node_vtable stereoVtable = {processStereo, nullptr, 1, 1, 0};

}

AudioPlayer::Impl::~Impl(){
  if (soundInit)
    ma_sound_uninit(&sound);
  if (stereo && stereo->init)
    ma_node_uninit(&stereo->base, nullptr);
  if (decoderInit)
    ma_decoder_uninit(&decoder);
}

AudioPlayer::AudioPlayer(std::unique_ptr<Impl> impl) : impl_(std::move(impl)){
}

AudioPlayer::~AudioPlayer(){
}

void AudioPlayer::play(bool loop){
  ma_sound_set_looping(&impl_->sound, loop ? MA_TRUE : MA_FALSE);
  //starting at the end rewinds
  ma_sound_start(&impl_->sound);
}

void AudioPlayer::stop(){
  ma_sound_stop(&impl_->sound);
  //done by the mixer before it reads again
  ma_sound_seek_to_pcm_frame(&impl_->sound, 0);
}

void AudioPlayer::pause(){
  ma_sound_stop(&impl_->sound);
}

bool AudioPlayer::isPlaying() const{
  return ma_sound_is_playing(&impl_->sound) != MA_FALSE;
}

bool AudioPlayer::isLooping() const{
  return ma_sound_is_looping(&impl_->sound) != MA_FALSE;
}

void AudioPlayer::setVolume(float volume){
  ma_sound_set_volume(&impl_->sound, std::max(volume, 0.0f));
}

float AudioPlayer::getVolume() const{
  return ma_sound_get_volume(&impl_->sound);
}

void AudioPlayer::setPitch(float pitch){
  ma_sound_set_pitch(&impl_->sound, std::max(pitch, 0.01f));
}

void AudioPlayer::setEffect(AudioEffect* effect){
  impl_->target = effect ? AudioInternal::effectNode(*effect) : AudioInternal::groupNode(*impl_->audio, impl_->group);
  ma_node* last = impl_->stereo ? (ma_node*)&impl_->stereo->base : (ma_node*)&impl_->sound;
  ma_node_attach_output_bus(last, 0, impl_->target, 0);
}

void AudioPlayer::setStereo(float left, float right, float highs, float cutoff){
  Impl& p = *impl_;
  bool make = !p.stereo;
  std::unique_ptr<StereoNode> made(make ? new StereoNode() : nullptr);
  StereoNode& stereo = make ? *made : *p.stereo;
  stereo.left = (std::max)(left, 0.0f);
  stereo.right = (std::max)(right, 0.0f);
  stereo.highs = highs;
  stereo.cutoff = (std::max)(cutoff, 1.0f);
  if (!make)
    return;
  stereo.rate = (float)ma_engine_get_sample_rate(&p.audio->engine);
  ma_uint32 channels = 2;
  ma_node_config config = ma_node_config_init();
  config.vtable = &stereoVtable;
  config.pInputChannels = &channels;
  config.pOutputChannels = &channels;
  if (ma_node_init(ma_engine_get_node_graph(&p.audio->engine), &config, nullptr, &stereo.base) != MA_SUCCESS)
    return;
  stereo.init = true;
  p.stereo = std::move(made);
  ma_node_attach_output_bus(&p.stereo->base, 0, p.target ? p.target : AudioInternal::groupNode(*p.audio, p.group), 0);
  ma_node_attach_output_bus(&p.sound, 0, &p.stereo->base, 0);
}

double AudioPlayer::getLength() const{
  return (double)impl_->length/impl_->sampleRate;
}

double AudioPlayer::getPosition() const{
  ma_uint64 cursor = 0;
  if (ma_sound_get_cursor_in_pcm_frames(&impl_->sound, &cursor) != MA_SUCCESS)
    return 0;
  return (double)cursor/impl_->sampleRate;
}

void AudioPlayer::seek(double seconds){
  ma_sound_seek_to_pcm_frame(&impl_->sound, (ma_uint64)(std::max(seconds, 0.0)*impl_->sampleRate));
}
