// Portable playback vocabulary. No editor tree or font engine is needed.
// GPL-3.0-or-later.
#pragma once
#include <string>
#include <vector>

namespace athena::slides::motion {
inline constexpr int max_duration_ms= 600000;
struct transition {
  std::string type= "none", direction= "left";
  int duration= 500;
};
struct event_frame { std::string id, name, trigger= "manual"; };
struct effect {
  std::string frame, category= "entrance", type= "appear", direction= "left";
  int duration= 500;
};
struct object {
  std::vector<int> source_path;
  std::vector<effect> effects;
};
struct page {
  transition change;
  std::vector<event_frame> frames;
  std::vector<object> objects;
};
}
