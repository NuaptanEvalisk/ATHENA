// Live timing and playback thumbnails stay on the GUI thread.
#pragma once
#include "App/Runtime/actor_transport.hpp"
#include "App/Runtime/rehearsal.hpp"
#include <QElapsedTimer>
#include <QImage>

using QTMRehearsalPages= std::vector<athena::rehearsal::page>;

class QTMRehearsalSession {
  QElapsedTimer clock;
  qint64 accumulated= 0;
  int step= 0;
  bool active= false, paused= false;
  qint64 pending () const { return active && !paused ? clock.elapsed () : 0; }
  void settle ();
public:
  athena::rehearsal::report report;
  explicit QTMRehearsalSession (QTMRehearsalPages pages);
  void enter (int index, int initialStep);
  void changeStep (int index);
  void leave ();
  void discardVisit ();
  void setPaused (bool value);
  qint64 elapsed () const { return accumulated + pending (); }
  qint64 current () const { return active ? report.visits.back ().duration + pending () : 0; }
};

QString rehearsal_duration (qint64 ms);
void rehearsal_pane_show ();
void rehearsal_finished (athena_actor_id actor, athena::rehearsal::report report, QList<QImage> images);
