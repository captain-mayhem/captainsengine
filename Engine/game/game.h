#ifndef CGE_GAME_H
#define CGE_GAME_H

#include <cge_export.h>

#include <memory>
#include <string>

#include "../renderer/camera.h"
#include "../renderer/gfxtypes.h"
#include "../renderer/level.h"
#include "project.h"

namespace CGE{

class ForwardRenderer;
class Image;

namespace Gfx{
class DrawContext;
class RenderTarget;
}

//! A game made in the editor, running: its project file and the level it plays
/*! What the runner (CGERunner) runs. The project is a folder or a zip of
    one, which becomes the assets' root (Assets) until close; its levels name
    their models relative to it. The time goes on only by advance, so the
    same calls give the same game. */
class CGE_API Game{
public:
  Game();
  ~Game();
  Game(const Game&) = delete;
  Game& operator=(const Game&) = delete;

  //! opens a project: its folder, its project.json, or a zip with project.json at its top; empty: the assets as they are
  /*! False (with the reason) if there is no such project or its project
      file is broken. A folder without a project file is taken with the
      default settings (hasProjectFile), to play one of its levels. */
  bool open(const std::string& source, std::string* error = nullptr);
  //! ends the level and gives the assets' root back
  void close();
  const ProjectSettings& getSettings() const {return mSettings;}
  bool hasProjectFile() const {return mHasProjectFile;}

  //! starts a level (an asset, or an absolute path) from its beginning; empty: the project's main level
  /*! False (with the reason) if it can't be read. What the level had to
      leave out is in getLevel().getWarnings(). */
  bool start(const std::string& level = "", std::string* error = nullptr);
  //! ends the level and frees its models and textures; the project stays open. Before the render device goes or is lost
  void stop();
  //! the level's file, as start was given it; empty without a level
  const std::string& getLevelFile() const {return mLevelFile;}
  Level& getLevel() {return *mLevel;}

  //! the time goes on by dt seconds: the physics steps that are due, then one step of the game
  void advance(double dt);
  //! the time since start, in seconds
  double getTime() const {return mTime;}
  //! the physics steps since start: ProjectSettings::physicsRate per second
  long long getPhysicsSteps() const {return mPhysicsSteps;}

  //! the renderer's resources; before drawing, and again after a lost device
  bool createResources(Gfx::DrawContext& ctx);
  void releaseResources(Gfx::DrawContext& ctx);
  //! draws the level through its start camera into output (a pass's target and clearing), width x height pixels
  void render(Gfx::DrawContext& ctx, const Gfx::PassDesc& output, int width, int height);
  //! draws the level as render does into an image (RGB, the top row first), whatever the window's size; in a frame, outside passes
  /*! With as many samples per pixel as the window has. False if the device
      can't make the targets. */
  bool capture(Gfx::DrawContext& ctx, int width, int height, Image& image);

private:
  void physicsProcess(double dt);
  void process(double dt);

  ProjectSettings mSettings;
  bool mHasProjectFile;
  bool mOpen;
  //! the assets' root before open, and the zip mounted by it
  std::string mOldRoot;
  std::string mArchive;
  std::unique_ptr<Level> mLevel;
  std::string mLevelFile;
  Camera mCamera;
  double mTime;
  long long mPhysicsSteps;
  std::unique_ptr<ForwardRenderer> mRenderer;
  bool mResources;
  //! capture's targets: the one drawn into, and with multisampling the one it is resolved into
  std::unique_ptr<Gfx::RenderTarget> mTarget;
  std::unique_ptr<Gfx::RenderTarget> mResolved;
};

}

#endif
