/******************************************************************************
* MODULE     : QTMSlideshowWindow.hpp
* DESCRIPTION: Independent read-only slideshow window backed by BufferActor
******************************************************************************/
#ifndef ATHENA_QTM_SLIDESHOW_WINDOW_HPP
#define ATHENA_QTM_SLIDESHOW_WINDOW_HPP

#include "App/Runtime/actor_transport.hpp"
#include "UI/Qt/Document/QTMRehearsal.hpp"
#include <QJsonObject>
#include <QHash>
#include <QString>

class editor_rep;

// Only value snapshots cross threads; typesetting and recording remain actor-owned.
struct QTMSlideshowPlan {
  int count= 0, initial= 0;
  QList<QPair<QString,int>> sections;
  QHash<QString,int> targets;
  QTMRehearsalPages rehearsal;
};
QTMSlideshowPlan qtm_slideshow_prepare (editor_rep* editor, bool current, bool rehearse,
                                        int page= 0);

struct QTMSlideshowState {
  bool active= false, loaded= false, finished= false, rehearsal= false, paused= false;
  bool animating= false;
  int page= 0, count= 0, step= 0, steps= 0;
  qint64 elapsed= 0, visit= 0;
};

// GUI thread only. Buffer-scoped controls never target the global PWA selection.
bool qtm_slideshow_available (athena_view_id view);
void qtm_slideshow_open (athena_actor_id actor, athena_view_id view, QTMSlideshowPlan plan);
QTMSlideshowState qtm_slideshow_control (athena_actor_id actor, const QString& command,
                                         int page= 0, athena_view_id view= ATHENA_NO_VIEW,
                                         QTMSlideshowPlan plan= {});

// GUI-thread presenter commands shared by the slideshow UI and admitted PWA.
void qtm_slideshow_presenter_action (const QString& command,
                                     const QJsonObject& arguments);

#endif
