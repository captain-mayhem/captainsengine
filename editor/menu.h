#ifndef MENU_H
#define MENU_H

//! the editor's user interface (ImGui): the tool window and its dialogs
class Menu{
public:
  //! builds the ImGui windows; called every frame from the render function
  static void render();
  //! the textures of the assets' pictures go, before the render device
  static void release();
  //! a bake of the level's lighting runs: the level mustn't change (the view's keys do nothing)
  static bool isBusy();
};

#endif

