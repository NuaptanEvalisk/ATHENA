#include "UI/Qt/Document/QTMRehearsal.hpp"

QTMRehearsalSession::QTMRehearsalSession (QTMRehearsalPages pages) {
  report.pages= std::move (pages);
}

// Only displayed scenes own time. Loading a scene between visits has no owner.
void QTMRehearsalSession::settle () {
  if (!active || paused) return;
  const auto delta= clock.restart ();
  auto& visit= report.visits.back ();
  visit.duration+= delta;
  visit.steps[step]+= delta;
  accumulated+= delta;
}

void QTMRehearsalSession::enter (int index, int initialStep) {
  report.visits.push_back ({index, 0, {}});
  step= initialStep;
  report.visits.back ().steps.resize (step+1);
  active= true;
  clock.start ();
}

void QTMRehearsalSession::changeStep (int index) {
  settle ();
  step= index;
  auto& times= report.visits.back ().steps;
  if (int (times.size ()) <= step) times.resize (step+1);
}

void QTMRehearsalSession::leave () {
  settle ();
  active= false;
}

void QTMRehearsalSession::discardVisit () {
  if (!active) return;
  active= false;
  accumulated-= report.visits.back ().duration;
  report.visits.pop_back ();
}

void QTMRehearsalSession::setPaused (bool value) {
  settle ();
  paused= value;
  clock.start ();
}

QString rehearsal_duration (qint64 ms) {
  return QStringLiteral ("%1:%2").arg (ms/60000, 2, 10, QChar ('0'))
    .arg (ms/1000%60, 2, 10, QChar ('0'));
}
