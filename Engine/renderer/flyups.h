#ifndef CGE_FLYUPS_H
#define CGE_FLYUPS_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../math/vector.h"
#include "material.h"

namespace CGE{

class Font;
struct TextStyle;

namespace Gfx{

class SpriteBatch;

//! how fly-ups move and look
struct FlyUpSettings{
  //! seconds each one lives
  float life = 1.1f;
  //! how far it rises in its life (y down: upwards), in the drawing's units
  float rise = 90;
  //! it starts this much larger and shrinks to its size in popTime seconds
  float pop = 0.5f;
  float popTime = 0.15f;
  //! the part of its life before it fades out (0 to 1)
  float fadeFrom = 0.55f;
  //! a new one that would start this close to one younger than its pop
  //! moves up by a line, so that they don't cover each other
  float spacing = 0;
};

//! Texts that rise and fade where something happened: points, bonuses
/*! add() starts one centred at a point; update() moves them on; draw()
    draws them with a font into a sprite batch (whose projection has y
    down), with the base style's outline and shadow. */
class CGE_API FlyUps{
public:
  //! one fly-up and where it is in its life
  struct Item{
    std::string text;
    //! where it started (its centre)
    Vec2f start;
    Color color = Color(1, 1, 1, 1);
    //! the text's size (0: the style's or the font's)
    float size = 0;
    //! seconds since it started
    float age = 0;
  };
  //! how an item is drawn now
  struct Look{
    //! its centre
    Vec2f position;
    float scale = 1;
    float alpha = 1;
  };

  FlyUpSettings& getSettings() {return settings_;}
  const FlyUpSettings& getSettings() const {return settings_;}

  //! starts a fly-up centred at the point
  void add(const std::string& text, const Vec2f& at, const Color& color = Color(1, 1, 1, 1), float size = 0);
  //! moves them on; the ones whose life is over go
  void update(float seconds);
  void clear() {items_.clear();}
  int getCount() const {return (int)items_.size();}
  const std::vector<Item>& getItems() const {return items_;}
  //! how an item is drawn now
  Look getLook(const Item& item) const;
  //! draws them (the style's size and colour are the items')
  void draw(SpriteBatch& batch, Font& font, const TextStyle& style) const;

private:
  FlyUpSettings settings_;
  std::vector<Item> items_;
};

}
}

#endif
