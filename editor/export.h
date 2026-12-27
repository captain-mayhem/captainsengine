#ifndef EXPORT_H
#define EXPORT_H

//! the export window: the project as a game for a platform (CGE::exportGame), made in the background
class Export{
public:
  //! shows the window with the project's settings (project.json)
  static void open();
  //! every frame, whether the window is shown or not
  static void window();
  //! cancels an export that runs, and waits for its end, when the editor ends
  static void release();
};

#endif
