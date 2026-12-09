// Presentation data shared by the editor and the standalone player.
// GPL-3.0-or-later.
#pragma once
#include "Document/Model/slide_motion_data.hpp"
#include <QImage>
#include <QRectF>
#include <QString>
#include <memory>
#include <utility>

struct QTMSlideLayer {
  QImage pixels;
  QRect rect;
  std::vector<int> owners;
};
struct QTMSlideScene {
  QSize size;
  QImage full;
  std::vector<QTMSlideLayer> layers;
  std::vector<QRectF> object_bounds;
  std::vector<std::pair<QRectF,QString>> links;
  athena::slides::motion::page motion;
};
