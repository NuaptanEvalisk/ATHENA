// GPL-3.0-or-later.
#pragma once
#include "UI/Qt/Document/QTMSlideTimeline.hpp"
#include <QColor>
#include <QHash>
#include <QSvgRenderer>

struct PlayerPage {
  std::shared_ptr<QTMSlideScene> scene= std::make_shared<QTMSlideScene> ();
  std::unique_ptr<QTMSlideTimeline> timeline;
  std::vector<std::unique_ptr<QSvgRenderer>> artwork;
  QColor background;
};
struct PlayerDeck {
  std::vector<PlayerPage> pages;
  QList<QPair<QString,int>> sections;
  QHash<QString,int> targets;
  static PlayerDeck open (const QString& file);
};
