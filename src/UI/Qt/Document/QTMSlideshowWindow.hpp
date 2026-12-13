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

// Only value snapshots cross threads; typesetting and recording remain actor-owned.
void qtm_slideshow_open (athena_actor_id actor, athena_view_id view,
                         int page_count, int initial_page,
                         QList<QPair<QString,int>> sections, QHash<QString,int> targets,
                         QTMRehearsalPages rehearsal);

// GUI-thread presenter commands shared by the slideshow UI and admitted PWA.
void qtm_slideshow_presenter_action (const QString& command,
                                     const QJsonObject& arguments);

#endif
