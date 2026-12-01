#include "flyups.h"

#include <algorithm>
#include <cmath>

#include "font.h"
#include "spritebatch.h"

using namespace CGE;
using namespace CGE::Gfx;

void FlyUps::add(const std::string& text, const Vec2f& at, const Color& color, float size){
  Item item;
  item.text = text;
  item.start = at;
  item.color = color;
  item.size = size;
  //one still popping at nearly the same place: this one goes above it
  if (settings_.spacing > 0){
    for (bool moved = true; moved;){
      moved = false;
      for (const Item& other : items_){
        if (other.age >= settings_.popTime)
          continue;
        if (std::fabs(other.start.x - item.start.x) < settings_.spacing*2 &&
            std::fabs(other.start.y - item.start.y) < settings_.spacing){
          item.start.y = other.start.y - settings_.spacing;
          moved = true;
        }
      }
    }
  }
  items_.push_back(item);
}

void FlyUps::update(float seconds){
  if (seconds <= 0)
    return;
  for (Item& item : items_)
    item.age += seconds;
  const float life = settings_.life;
  items_.erase(std::remove_if(items_.begin(), items_.end(), [life](const Item& item){return item.age >= life;}),
    items_.end());
}

FlyUps::Look FlyUps::getLook(const Item& item) const{
  Look look;
  const float life = (std::max)(0.001f, settings_.life);
  const float t = (std::min)(1.0f, (std::max)(0.0f, item.age/life));
  //it rises fast at first and slows down
  const float eased = 1 - (1 - t)*(1 - t);
  look.position = Vec2f(item.start.x, item.start.y - settings_.rise*eased);
  if (settings_.popTime > 0 && item.age < settings_.popTime)
    look.scale = 1 + settings_.pop*(1 - item.age/settings_.popTime);
  const float fadeFrom = (std::min)(0.999f, (std::max)(0.0f, settings_.fadeFrom));
  if (t > fadeFrom)
    look.alpha = 1 - (t - fadeFrom)/(1 - fadeFrom);
  return look;
}

void FlyUps::draw(SpriteBatch& batch, Font& font, const TextStyle& style) const{
  for (const Item& item : items_){
    const Look look = getLook(item);
    if (look.alpha <= 0)
      continue;
    TextStyle s = style;
    const float size = item.size > 0 ? item.size : (style.size > 0 ? style.size : font.getDesc().size);
    s.size = size*look.scale;
    s.align = TextAlign::Center;
    s.wrapWidth = 0;
    s.color = item.color;
    s.color.a *= look.alpha;
    s.outlineColor.a *= look.alpha;
    s.shadowColor.a *= look.alpha;
    //centred on its position
    font.draw(batch, look.position.x, look.position.y - font.getLineHeight(s.size)/2, item.text, s);
  }
}
