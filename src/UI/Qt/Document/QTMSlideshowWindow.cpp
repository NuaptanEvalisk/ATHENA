/******************************************************************************
* MODULE     : QTMSlideshowWindow.cpp
* DESCRIPTION: Independent, non-editable, actor-rendered slide presentation
******************************************************************************/
#include "UI/Qt/Document/QTMSlideshowWindow.hpp"
#include "UI/Qt/Document/QTMSlideScene.hpp"
#include "UI/Qt/Document/QTMSlideCanvas.hpp"
#include "UI/Qt/Editor/QTMRenderService.hpp"
#include "App/Runtime/buffer_actor.hpp"
#include "App/Runtime/actor_ui_bridge.hpp"
#include "UI/Qt/Integrations/QTMPresenterPwa.hpp"
#include "UI/Qt/Commands/QTMCommandRegistry.hpp"
#include "UI/Qt/Shell/QTMMainTabWindow.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include "boot.hpp"
#include "athena_build_info.hpp"

#include <QApplication>
#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QDialog>
#include <QElapsedTimer>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QKeyEvent>
#include <QLabel>
#include <QListView>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QJsonObject>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QTextDocument>
#include <QTextOption>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWidgetAction>
#include <QVariantAnimation>
#include <QQuickItem>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <functional>

namespace {

const QColor playbackBackdrop (14, 16, 20);

class QTMSlideshowWindow;
QList<QPointer<QTMSlideshowWindow>> presenter_windows;

bool slideshow_option (const char* name, const char* fallback= "on") {
  return get_preference (name, fallback) == "on";
}

QString slideshow_setting (const char* name, const char* fallback) {
  return to_qstring (get_preference (name, fallback));
}

struct slide_image {
  QImage pixels;
  QSize render_size;
  std::shared_ptr<const QTMSlideScene> scene;
};

class RehearsalClock final: public QWidget {
  QLabel* times;
  QToolButton* pause;
  QPoint offset;
protected:
  void paintEvent (QPaintEvent*) override {
    QPainter p (this);
    p.setRenderHint (QPainter::Antialiasing);
    QColor bg= palette ().window ().color ();
    bg.setAlpha (232);
    p.setBrush (bg);
    p.setPen (palette ().mid ().color ());
    p.drawRoundedRect (rect ().adjusted (0,0,-1,-1), 6, 6);
  }
  void mousePressEvent (QMouseEvent* event) override {
    offset= event->position ().toPoint ();
  }
  void mouseMoveEvent (QMouseEvent* event) override {
    if (event->buttons () & Qt::LeftButton)
      place (pos () + event->position ().toPoint () - offset);
  }
public:
  RehearsalClock (QWidget* parent, std::function<void(const QString&)> action):
    QWidget (parent) {
    auto* row= new QHBoxLayout (this);
    row->setContentsMargins (10, 5, 6, 5);
    times= new QLabel (this);
    times->setAttribute (Qt::WA_TransparentForMouseEvents);
    setCursor (Qt::SizeAllCursor);
    row->addWidget (times);
    const auto button= [&] (QStyle::StandardPixmap icon, QString tip, QString command) {
      auto* b= new QToolButton (this);
      b->setCursor (Qt::ArrowCursor);
      b->setFocusPolicy (Qt::NoFocus);
      b->setToolTip (tip);
      b->setAccessibleName (tip);
      b->setIcon (style ()->standardIcon (icon));
      connect (b, &QToolButton::clicked, this, [action, command] { action (command); });
      row->addWidget (b);
      return b;
    };
    pause= button (QStyle::SP_MediaPause, tr ("Pause timer"), "timer-pause");
    button (QStyle::SP_MediaSkipBackward, tr ("Restart this slide"), "timer-reset");
    button (QStyle::SP_MediaStop, tr ("Finish rehearsal"), "end");
    move (14,14);
  }
  void place (QPoint point) {
    move (std::clamp (point.x (), 0, std::max (0, parentWidget ()->width ()-width ())),
          std::clamp (point.y (), 0, std::max (0, parentWidget ()->height ()-height ())));
  }
  void refresh (qint64 current, qint64 total, bool paused) {
    const auto text= tr ("%1  %2\nTotal  %3")
      .arg (paused ? tr ("Paused") : tr ("Slide"), rehearsal_duration (current), rehearsal_duration (total));
    if (times->text () == text) return;
    times->setText (text);
    pause->setIcon (style ()->standardIcon (paused ? QStyle::SP_MediaPlay : QStyle::SP_MediaPause));
    pause->setToolTip (paused ? tr ("Resume timer") : tr ("Pause timer"));
    pause->setAccessibleName (pause->toolTip ());
    adjustSize ();
    place (pos ());
  }
};

class QTMSlideshowWindow final: public QWidget {
  athena_actor_id actor_;
  athena_view_id view_;
  const int count_;
  const QList<QPair<QString,int>> sections_;
  const QHash<QString,int> targets_;
  int page_;
  bool finished_= false;
  bool blackout_= false;
  bool pointerVisible_= false;
  QPointF pointerPosition_;
  bool presenterTimerPaused_= false;
  QElapsedTimer presenterTimer_;
  qint64 pausedTimeMs_= 0;
  std::unique_ptr<QTMRehearsalSession> rehearsal_;
  RehearsalClock* clock_= nullptr;
  bool panZoom_= false;
  bool panning_= false;
  QPoint lastPointer_;
  QPointF pan_;
  qreal zoom_= 1.0;
  const QString visibility_;
  const QString location_;
  QTMSlideCanvas* canvas_= nullptr;
  std::unique_ptr<QTMSlideTimeline> timeline_;
  QVariantAnimation motion_;
  bool transitionRunning_= false;
  bool pageLoaded_= false;
  bool enterAtEnd_= false;
  int completed_= 0;
  int elapsed_= -1;
  QImage previousImage_;
  QImage presenterImage_;
  QHash<int, slide_image> images_;
  QTimer poll_;
  QTimer resizeDebounce_;
  QElapsedTimer requestAge_;
  std::uint64_t session_;
  std::uint64_t serial_= 0;
  std::uint64_t pendingSerial_= 0;
  int pendingPage_= -1;
  QSize pendingSize_;
  QWidget* controls_= nullptr;
  QSlider* progress_= nullptr;
  QLabel* pageCount_= nullptr;
  QPointer<QDialog> panorama_;
  QPointer<QListWidget> panoramaList_;

  bool isCurrentPresenter () const {
    for (int i=presenter_windows.size ()-1; i>=0; --i)
      if (presenter_windows[i] && presenter_windows[i]->isVisible ())
        return presenter_windows[i] == this;
    return false;
  }

  void broadcastPresenter () const {
    if (rehearsal_) clock_->refresh (rehearsal_->current (), rehearsal_->elapsed (), presenterTimerPaused_);
    if (!isCurrentPresenter ()) return;
    const auto image= [this] (int index) -> QImage {
      const auto it= images_.constFind (index);
      return it == images_.cend () ? QImage {} : it->pixels;
    };
    const auto state= playbackState ();
    const QJsonObject status {
      {"active", true}, {"page", page_+1}, {"count", count_},
      {"finished", finished_}, {"black", blackout_},
      {"rehearsal", bool (rehearsal_)},
      {"slideSeconds", state.visit/1000.0},
      {"canPrevious", page_ > 0 || completed_ > 0 || elapsed_ >= 0},
      {"timerPaused", presenterTimerPaused_},
      {"elapsedSeconds", state.elapsed/1000.0}};
    qtm_presenter_pwa_publish (status, presenterImage_.isNull () ? image (page_) : presenterImage_,
                               page_+1 < count_ ? image (page_+1) : QImage {});
  }

  QSize renderSize () const {
    const qreal dpr= devicePixelRatioF ();
    return QSize (
      std::clamp (int (width () * dpr * zoom_), 1, 16384),
      std::clamp (int (height () * dpr * zoom_), 1, 16384));
  }

  bool ready (int index) const {
    const auto found= images_.constFind (index);
    return found != images_.cend () &&
           found->render_size == renderSize () &&
           !found->pixels.isNull ();
  }

  void requestFrame (int index) {
    if (pendingPage_ >= 0) return;
    const QSize size= renderSize ();
    const std::uint64_t newSerial= ++serial_;
    if (!buffer_actor::try_submit_to (
          actor_, actor_command_kind::render_slideshow_frame, view_,
          ATHENA_NO_BLOB, ATHENA_NO_BLOB, EXECUTION_CAPABILITY_BUFFER,
          static_cast<std::uint64_t> (index), 0,
          static_cast<std::uint64_t> (size.width ()),
          static_cast<std::uint64_t> (size.height ()),
          session_, newSerial)) return;
    pendingPage_= index;
    pendingSerial_= newSerial;
    pendingSize_= size;
    requestAge_.restart ();
  }

  void syncPanorama () {
    if (!panoramaList_) return;
    for (int i=0; i<std::min (count_, panoramaList_->count ()); ++i) {
      const auto found= images_.constFind (i);
      if (found == images_.cend () || found->pixels.isNull ()) continue;
      auto* item= panoramaList_->item (i);
      if (!item->icon ().isNull ()) continue;
      item->setIcon (QPixmap::fromImage (found->pixels.scaled (
        QSize (190, 108), Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    }
  }

  void pollFrames () {
    if (pendingPage_ >= 0 && requestAge_.elapsed () > 15000)
      pendingPage_= -1;
    if (pendingPage_ >= 0 || finished_) return;
    if (!ready (page_)) { requestFrame (page_); return; }
    // Fill other slides in the background. Fast navigation then usually needs
    // no actor work, and images remain cached for the presentation's lifetime.
    for (int delta=1; delta<count_; ++delta) {
      const int following= page_+delta;
      const int preceding= page_-delta;
      if (following < count_ && !ready (following)) {
        requestFrame (following);
        break;
      }
      if (preceding >= 0 && !ready (preceding)) {
        requestFrame (preceding);
        break;
      }
    }
  }

  void showMotionState (bool preview= true) {
    if (!timeline_ || !canvas_) return;
    canvas_->setStates (timeline_->state (completed_, elapsed_));
    if (preview) presenterImage_= canvas_->currentImage ();
  }

  void startBatch () {
    if (!timeline_ || completed_ >= int (timeline_->batches ().size ())) return;
    if (rehearsal_) rehearsal_->changeStep (completed_+1);
    transitionRunning_= false;
    elapsed_= 0;
    motion_.setDuration (std::max (1, timeline_->batches ()[completed_].duration));
    motion_.setStartValue (0.0);
    motion_.setEndValue (double (timeline_->batches ()[completed_].duration));
    motion_.start ();
    showMotionState ();
  }

  void enterScene (std::shared_ptr<const QTMSlideScene> scene) {
    canvas_->setScene (scene);
    timeline_= std::make_unique<QTMSlideTimeline> (scene);
    if (pageLoaded_) { showMotionState (); return; }
    pageLoaded_= true;
    completed_= enterAtEnd_ ? int (timeline_->batches ().size ()) : 0;
    elapsed_= -1;
    showMotionState ();
    if (rehearsal_) {
      auto& names= rehearsal_->report.pages[page_].steps;
      if (names.empty ()) {
        names.push_back (tr ("Initial content").toStdString ());
        for (const auto& batch: timeline_->batches ()) {
          QStringList labels;
          for (int i=batch.first; i<batch.end; ++i) {
            const auto& name= scene->motion.frames[i].name;
            if (!name.empty ()) labels.append (QString::fromStdString (name));
          }
          names.push_back ((labels.isEmpty () ? tr ("Step %1").arg (names.size ()) : labels.join (", ")).toStdString ());
        }
      }
      rehearsal_->enter (page_, completed_);
    }
    if (!enterAtEnd_ && previousImage_.isNull () && scene->motion.change.type != "none") {
      previousImage_= QImage (scene->full.size (), QImage::Format_ARGB32_Premultiplied);
      previousImage_.fill (Qt::black);
    }
    canvas_->setTransition (previousImage_, scene->motion.change);
    canvas_->setProgress (1);
    if (!enterAtEnd_ && !previousImage_.isNull () && scene->motion.change.type != "none") {
      transitionRunning_= true;
      motion_.setDuration (scene->motion.change.duration);
      motion_.setStartValue (0.0); motion_.setEndValue (1.0);
      canvas_->setProgress (0);
      motion_.start ();
    }
    else if (!enterAtEnd_ && !timeline_->batches ().empty () && timeline_->batches ()[0].automatic)
      startBatch ();
    previousImage_= {};
  }

  void previous () {
    if (transitionRunning_) {
      motion_.stop ();
      transitionRunning_= false;
      if (page_ > 0) go (page_-1, true);
      else { canvas_->setProgress (1); showMotionState (); }
      return;
    }
    if (motion_.state () == QAbstractAnimation::Running) {
      motion_.stop ();
      transitionRunning_= false;
      canvas_->setProgress (1);
      elapsed_= -1;
      if (rehearsal_) rehearsal_->changeStep (completed_);
      showMotionState ();
    }
    else if (completed_ > 0) {
      --completed_;
      elapsed_= -1;
      if (rehearsal_) rehearsal_->changeStep (completed_);
      showMotionState ();
    }
    else if (page_ > 0) go (page_-1, true);
    broadcastPresenter ();
  }

  QToolButton* tool (QHBoxLayout* row, const QString& label,
                     const char* preference, std::function<void()> action) {
    auto* button= new QToolButton (controls_);
    button->setText (label);
    button->setFocusPolicy (Qt::NoFocus);
    if (slideshow_option (preference)) row->addWidget (button);
    else button->hide ();
    connect (button, &QToolButton::clicked, this,
             [action= std::move (action)] { action (); });
    return button;
  }

  void makeControls () {
    controls_= new QWidget (this);
    controls_->setObjectName (QStringLiteral ("athenaSlideshowControls"));
    controls_->setStyleSheet (
      QStringLiteral (
        "QWidget#athenaSlideshowControls {"
        "  background-color: rgba(20,24,28,230);"
        "  border: 1px solid #64717c; border-radius: 0px;"
        "}"
        "QWidget#athenaSlideshowControls QToolButton {"
        "  color: #f4f7fa; background-color: #303d49;"
        "  border: 1px solid #748493; border-radius: 0px;"
        "  padding: 5px 10px;"
        "}"
        "QWidget#athenaSlideshowControls QToolButton:hover {"
        "  color: #ffffff; background-color: #415769;"
        "  border-color: #a5bac9;"
        "}"
        "QWidget#athenaSlideshowControls QToolButton:pressed {"
        "  background-color: #54778a;"
        "}"
        "QWidget#athenaSlideshowControls QToolButton:disabled {"
        "  color: #9ba9b5; background-color: #29333c;"
        "  border-color: #49555f;"
        "}"
        "QWidget#athenaSlideshowControls QLabel {"
        "  color: #f4f7fa; background: transparent; border: none;"
        "  padding: 3px 6px;"
        "}"
        "QWidget#athenaSlideshowControls QSlider::groove:horizontal {"
        "  height: 6px; background: #5f6d78;"
        "  border: 1px solid #8795a0; border-radius: 0px;"
        "}"
        "QWidget#athenaSlideshowControls QSlider::sub-page:horizontal {"
        "  background: #7dd9c3; border-radius: 0px;"
        "}"
        "QWidget#athenaSlideshowControls QSlider::add-page:horizontal {"
        "  background: #5f6d78; border-radius: 0px;"
        "}"
        "QWidget#athenaSlideshowControls QSlider::handle:horizontal {"
        "  background: #c5f0e6; border: 1px solid #26343d;"
        "  border-radius: 0px; width: 12px; margin: -6px 0;"
        "}"
      ));
    auto* row= new QHBoxLayout (controls_);
    row->setContentsMargins (8, 3, 8, 3);
    row->setSpacing (4);
    tool (row, QStringLiteral ("|◀"), "slideshow control first",
          [this] { go (0); });
    tool (row, QStringLiteral ("◀"), "slideshow control previous",
          [this] { previous (); });
    tool (row, QStringLiteral ("▶"), "slideshow control next",
          [this] { next (); });
    tool (row, QStringLiteral ("▶|"), "slideshow control last",
          [this] { go (count_-1); });
    tool (row, tr ("Go to…"), "slideshow control go to",
          [this] { jumpDialog (); });
    tool (row, tr ("Panorama"), "slideshow control panorama",
          [this] { openPanorama (); });
    if (slideshow_option ("slideshow control progress")) {
      progress_= new QSlider (Qt::Horizontal, controls_);
      progress_->setRange (1, count_);
      progress_->setValue (page_+1);
      progress_->setFixedWidth (180);
      progress_->setFocusPolicy (Qt::NoFocus);
      progress_->setToolTip (tr ("Slide progress — drag to jump"));
      connect (progress_, &QSlider::sliderReleased, this, [this] {
        go (progress_->value ()-1);
      });
      row->addWidget (progress_);
      pageCount_= new QLabel (QStringLiteral ("%1/%2").arg (page_+1).arg (count_),
                              controls_);
      row->addWidget (pageCount_);
    }
    controls_->adjustSize ();
    positionControls ();
  }

  void positionControls () {
    if (!controls_) return;
    controls_->adjustSize ();
    const QSize size= controls_->sizeHint ();
    const int x= location_ == QStringLiteral ("left") ? 12 :
      location_ == QStringLiteral ("right") ? width ()-size.width ()-12 :
      (width ()-size.width ())/2;
    controls_->setGeometry (std::max (0, x),
      std::max (0, height ()-size.height ()-12),
      std::min (size.width (), width ()), size.height ());
    controls_->raise ();
  }

  void showControlsAt (const QPoint& pos) {
    if (!controls_ || finished_) return;
    if (visibility_ == QStringLiteral ("always")) {
      controls_->show ();
      return;
    }
    if (visibility_ == QStringLiteral ("never")) {
      controls_->hide ();
      return;
    }
    const bool nearBottom= pos.y () >= height ()-90;
    const bool nearControls= pos.x () >= controls_->x ()-70 &&
                             pos.x () <= controls_->geometry ().right ()+70;
    controls_->setVisible (controls_->underMouse () ||
                            (nearBottom && nearControls));
  }

  void go (int index, bool atEnd= false) {
    if (index < 0 || index >= count_) return;
    if (rehearsal_) rehearsal_->leave ();
    motion_.stop ();
    previousImage_= canvas_ ? canvas_->currentImage () : QImage ();
    transitionRunning_= false;
    enterAtEnd_= atEnd;
    pageLoaded_= false;
    completed_= 0;
    elapsed_= -1;
    timeline_.reset ();
    finished_= false;
    page_= index;
    pan_= {};
    zoom_= 1.0;
    blackout_= false;
    pointerVisible_= false;
    auto found= images_.constFind (page_);
    if (found != images_.cend ()) enterScene (found->scene);
    else { canvas_->hide (); presenterImage_= {}; }
    if (progress_) progress_->setValue (page_+1);
    if (pageCount_) pageCount_->setText (
      QStringLiteral ("%1/%2").arg (page_+1).arg (count_));
    if (controls_) controls_->setVisible (
      visibility_ == QStringLiteral ("always") &&
      controls_->layout ()->count () != 0);
    update ();
    pollFrames ();
    broadcastPresenter ();
  }

  void next () {
    if (finished_) { close (); return; }
    if (!pageLoaded_) return;
    if (motion_.state () == QAbstractAnimation::Running) {
      motion_.setCurrentTime (motion_.duration ());
      return;
    }
    if (timeline_ && completed_ < int (timeline_->batches ().size ())) {
      startBatch ();
      return;
    }
    if (page_+1 < count_) go (page_+1);
    else {
      finished_= true;
      if (rehearsal_) { close (); return; }
      if (controls_) controls_->hide ();
      update ();
      broadcastPresenter ();
    }
  }

  void jumpDialog () {
    bool accepted= false;
    const int choice= QInputDialog::getInt (
      this, tr ("Go to slide"), tr ("Slide number:"),
      page_+1, 1, count_, 1, &accepted);
    if (accepted) go (choice-1);
    activateWindow ();
    setFocus (Qt::OtherFocusReason);
  }

  void openPanorama () {
    if (panorama_) { panorama_->raise (); return; }
    auto* dialog= new QDialog (this);
    panorama_= dialog;
    dialog->setAttribute (Qt::WA_DeleteOnClose);
    dialog->setWindowTitle (tr ("Slide panorama — select a slide"));
    dialog->resize (std::min (1000, width ()-30),
                    std::min (720, height ()-30));
    auto* layout= new QVBoxLayout (dialog);
    auto* list= new QListWidget (dialog);
    panoramaList_= list;
    list->setViewMode (QListView::IconMode);
    list->setIconSize (QSize (190, 108));
    list->setGridSize (QSize (212, 146));
    list->setMovement (QListView::Static);
    list->setResizeMode (QListView::Adjust);
    list->setWrapping (true);
    for (int i=0; i<count_; ++i) {
      auto* item= new QListWidgetItem (tr ("Slide %1").arg (i+1), list);
      item->setTextAlignment (Qt::AlignHCenter);
    }
    list->setCurrentRow (page_);
    layout->addWidget (list);
    auto* dismiss= new QPushButton (tr ("Close panorama"), dialog);
    layout->addWidget (dismiss);
    connect (dismiss, &QPushButton::clicked, dialog, &QDialog::close);
    connect (list, &QListWidget::itemActivated, dialog,
             [this, dialog, list] (QListWidgetItem* item) {
               go (list->row (item));
               dialog->close ();
             });
    connect (list, &QListWidget::itemClicked, dialog,
             [this, dialog, list] (QListWidgetItem* item) {
               go (list->row (item));
               dialog->close ();
             });
    connect (dialog, &QObject::destroyed, this, [this] {
      panorama_.clear ();
      panoramaList_.clear ();
      setFocus ();
    });
    syncPanorama ();
    dialog->open ();
  }

  void changeZoom (qreal factor, const QPointF& at) {
    if (!panZoom_ || finished_) return;
    const qreal old= zoom_;
    zoom_= std::clamp (zoom_*factor, qreal (1.0), qreal (6.0));
    pan_= (pan_-at+QPointF (width ()/2.0, height ()/2.0)) * (zoom_/old) +
          at-QPointF (width ()/2.0, height ()/2.0);
    if (zoom_ == 1.0) pan_= {};
    resizeDebounce_.start ();
    update ();
  }

protected:
  void paintEvent (QPaintEvent*) override {
    QPainter painter (this);
    painter.fillRect (rect (), playbackBackdrop);
    if (canvas_) {
      canvas_->setVisible (pageLoaded_ && !finished_ && !blackout_);
      canvas_->setView (zoom_, pan_, finished_ || blackout_);
      canvas_->rootObject ()->setProperty ("pointerVisible", pointerVisible_);
      canvas_->rootObject ()->setProperty ("pointerPosition", pointerPosition_);
    }
    if (finished_) {
      QTextDocument message;
      QFont font= painter.font ();
      font.setPointSize (14);
      message.setDefaultFont (font);
      QTextOption option;
      option.setAlignment (Qt::AlignHCenter);
      option.setWrapMode (QTextOption::WrapAtWordBoundaryOrAnywhere);
      message.setDefaultTextOption (option);
      message.setTextWidth (std::max (1, width ()-48));
      message.setHtml (
        QStringLiteral ("<div align='center' style='color:white'>"
                        "<p style='font-size:22pt'>%1<br>%2</p>"
                        "<p style='margin-top:36px;font-size:18pt'><b>ATHENA %3</b></p>"
                        "<p>%4</p>"
                        "<p>%5 https://athena.evalisk.org/<br>"
                        "%6 https://github.com/nuaptanEvalisk/ATHENA</p></div>")
          .arg (tr ("End of slideshow.").toHtmlEscaped (),
                tr ("Press any key to exit.").toHtmlEscaped (),
                QString::fromLatin1 (ATHENA_APP_VERSION).toHtmlEscaped (),
                tr ("ATHENA is free software licensed under the GNU GPL v3.").toHtmlEscaped (),
                tr ("Website:").toHtmlEscaped (),
                tr ("Source code:").toHtmlEscaped ()));
      painter.translate (24, std::max (0.0, (height ()-message.size ().height ())/2));
      message.drawContents (&painter);
      return;
    }
    if (blackout_) {
      painter.fillRect (rect (), Qt::black);
      return;
    }
    auto found= images_.constFind (page_);
    if (found == images_.cend () || found->pixels.isNull ()) {
      painter.setPen (Qt::white);
      painter.drawText (rect (), Qt::AlignCenter,
                        tr ("Rendering slide %1…").arg (page_+1));
      return;
    }
    if (pageLoaded_) return;
    const QImage& pixels= found->pixels;
    const double factor= std::min (double (width ())/pixels.width (),
                                   double (height ())/pixels.height ());
    const QSizeF imageSize (pixels.width ()*factor*zoom_,
                            pixels.height ()*factor*zoom_);
    const QPointF at ((width ()-imageSize.width ())/2 + pan_.x (),
                       (height ()-imageSize.height ())/2 + pan_.y ());
    painter.setRenderHint (QPainter::SmoothPixmapTransform);
    painter.drawImage (QRectF (at, imageSize), pixels);
    if (pointerVisible_) {
      const QPointF pos= at + QPointF (
        pointerPosition_.x () * imageSize.width (),
        pointerPosition_.y () * imageSize.height ());
      painter.setRenderHint (QPainter::Antialiasing);
      painter.setPen (QPen (Qt::white, 1.5));
      painter.setBrush (QColor (255, 35, 45, 230));
      painter.drawEllipse (pos, 7, 7);
    }
  }

  void keyPressEvent (QKeyEvent* event) override {
    if (finished_) {
      if (event->key () == Qt::Key_Left || event->key () == Qt::Key_Up ||
          event->key () == Qt::Key_PageUp || event->key () == Qt::Key_Backspace)
        go (count_-1, true);
      else close ();
      return;
    }
    const Qt::KeyboardModifiers mods= event->modifiers () &
      (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier);
    if (mods == Qt::ControlModifier && event->key () == Qt::Key_G) {
      jumpDialog ();
      return;
    }
    if (mods != Qt::NoModifier) { event->ignore (); return; }
    switch (event->key ()) {
    case Qt::Key_Escape: close (); return;
    case Qt::Key_Space:
    case Qt::Key_Return:
    case Qt::Key_Enter:
    case Qt::Key_Right:
    case Qt::Key_Down:
    case Qt::Key_PageDown: next (); return;
    case Qt::Key_Left:
    case Qt::Key_Up:
    case Qt::Key_Backspace:
    case Qt::Key_PageUp: previous (); return;
    case Qt::Key_Home: go (0); return;
    case Qt::Key_End: go (count_-1); return;
    case Qt::Key_B:
      blackout_= !blackout_;
      update ();
      broadcastPresenter ();
      return;
    default: event->accept (); return; // Presentation never edits the source.
    }
  }

  void contextMenuEvent (QContextMenuEvent* event) override {
    if (finished_) { event->accept (); return; }
    QMenu menu (this);
    QAction* first= menu.addAction (tr ("First slide"));
    QAction* previous= menu.addAction (tr ("Previous step"));
    QAction* nextAction= menu.addAction (tr ("Next step"));
    QAction* last= menu.addAction (tr ("Last slide"));
    first->setEnabled (page_ > 0);
    previous->setEnabled (page_ > 0 || completed_ > 0 || motion_.state () == QAbstractAnimation::Running);
    last->setEnabled (page_+1 < count_);
    menu.addSeparator ();
    QAction* jump= menu.addAction (tr ("Go to slide…  Ctrl+G"));
    if (!sections_.isEmpty ()) {
      auto* chapters= menu.addMenu (tr ("Go to section"));
      for (const auto& [title, index]: sections_)
        connect (chapters->addAction (title), &QAction::triggered, this,
                 [this, index] { go (index); });
    }
    QAction* panorama= menu.addAction (tr ("Panorama"));
    auto* slider= new QSlider (Qt::Horizontal, &menu);
    slider->setRange (1, count_);
    slider->setValue (page_+1);
    slider->setMinimumWidth (185);
    auto* progress= new QWidgetAction (&menu);
    progress->setDefaultWidget (slider);
    menu.addAction (progress);
    connect (slider, &QSlider::sliderReleased, &menu, [this, slider] {
      go (slider->value ()-1);
    });
    menu.addSeparator ();
    QAction* exit= menu.addAction (tr ("End slideshow  Esc"));
    const QAction* chosen= menu.exec (event->globalPos ());
    if (chosen == first) go (0);
    else if (chosen == previous) this->previous ();
    else if (chosen == nextAction) this->next ();
    else if (chosen == last) go (count_-1);
    else if (chosen == jump) jumpDialog ();
    else if (chosen == panorama) openPanorama ();
    else if (chosen == exit) close ();
    event->accept ();
  }

  void mouseMoveEvent (QMouseEvent* event) override {
    if (panning_ && panZoom_) {
      pan_+= event->position ()-QPointF (lastPointer_);
      lastPointer_= event->position ().toPoint ();
      update ();
    }
    else showControlsAt (event->position ().toPoint ());
  }

  void mousePressEvent (QMouseEvent* event) override {
    if (panZoom_ && zoom_ > 1 && event->button () == Qt::LeftButton) {
      panning_= true;
      lastPointer_= event->position ().toPoint ();
      setCursor (Qt::ClosedHandCursor);
      event->accept ();
      return;
    }
    QWidget::mousePressEvent (event);
  }

  void mouseReleaseEvent (QMouseEvent* event) override {
    if (panning_ && event->button () == Qt::LeftButton) {
      panning_= false;
      unsetCursor ();
      event->accept ();
      return;
    }
    if (event->button () == Qt::LeftButton) {
      event->accept ();
      const auto found= images_.constFind (page_);
      if (pageLoaded_ && !transitionRunning_ && !finished_ && !blackout_ && found != images_.cend ()) {
        const QSizeF size= found->pixels.size ();
        const qreal fit= std::min (width ()/size.width (), height ()/size.height ()) * zoom_;
        const QPointF p= (event->position () - QPointF (width ()/2.,height ()/2.) - pan_) / fit +
                         QPointF (size.width ()/2., size.height ()/2.);
        for (const auto& [area, ref]: found->scene->links)
          if (area.contains (p) && targets_.contains (ref)) { go (targets_.value (ref)); return; }
      }
      next (); return;
    }
    QWidget::mouseReleaseEvent (event);
  }

  void wheelEvent (QWheelEvent* event) override {
    if (panZoom_ && (event->modifiers () == Qt::ControlModifier || zoom_ > 1)) {
      changeZoom (std::pow (1.2, event->angleDelta ().y ()/120.0),
                  event->position ());
    }
    else if (event->angleDelta ().y () < 0) next ();
    else if (event->angleDelta ().y () > 0) previous ();
    event->accept ();
  }

  bool event (QEvent* e) override {
    if (e->type () == QEvent::NativeGesture && panZoom_) {
      auto* native= static_cast<QNativeGestureEvent*> (e);
      if (native->gestureType () == Qt::ZoomNativeGesture) {
        changeZoom (1.0+native->value (), native->position ());
        return true;
      }
    }
    return QWidget::event (e);
  }

  void resizeEvent (QResizeEvent* event) override {
    QWidget::resizeEvent (event);
    if (canvas_) canvas_->setGeometry (rect ());
    if (clock_) clock_->place (clock_->pos ());
    positionControls ();
    resizeDebounce_.start ();
  }

  void closeEvent (QCloseEvent* event) override {
    poll_.stop ();
    motion_.stop ();
    if (rehearsal_) {
      rehearsal_->leave ();
      auto& report= rehearsal_->report;
      report.complete= finished_;
      if (!report.visits.empty ()) {
        QList<QImage> thumbnails (count_);
        for (auto it= images_.cbegin (); it != images_.cend (); ++it) {
          auto& thumb= thumbnails[it.key ()];
          thumb= it->pixels.scaled (240, 150, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        rehearsal_finished (actor_, std::move (report), std::move (thumbnails));
      }
      rehearsal_.reset ();
    }
    // Restore the editor at the slide last presented, without permitting any
    // editing inside the separate read-only projection window.
    (void) buffer_actor::try_submit_to (
      actor_, actor_command_kind::activate_thumbnail_page, view_,
      ATHENA_NO_BLOB, ATHENA_NO_BLOB, EXECUTION_CAPABILITY_BUFFER,
      static_cast<std::uint64_t> (page_));
    presenter_windows.removeAll (QPointer<QTMSlideshowWindow> (this));
    bool another= false;
    for (int i=presenter_windows.size ()-1; i>=0; --i)
      if (presenter_windows[i] && presenter_windows[i]->isVisible ()) {
        presenter_windows[i]->broadcastPresenter ();
        another= true;
        break;
      }
    if (!another) qtm_presenter_pwa_clear ();
    QWidget::closeEvent (event);
  }

public:
  QTMSlideshowWindow (athena_actor_id actor, athena_view_id view,
                      int count, int initial, QList<QPair<QString,int>> sections, QHash<QString,int> targets,
                      QTMRehearsalPages rehearsal):
    actor_ (actor), view_ (view), count_ (count), sections_ (std::move (sections)), targets_ (std::move (targets)),
    page_ (std::clamp (initial, 0, count-1)),
    panZoom_ (slideshow_option ("slideshow pan zoom", "off")),
    visibility_ (slideshow_setting ("slideshow controls visibility", "hover")),
    location_ (slideshow_setting ("slideshow controls location", "center")) {
    static std::atomic<std::uint64_t> nextSession {1};
    session_= nextSession.fetch_add (1, std::memory_order_relaxed);
    presenterTimer_.start ();
    setWindowTitle (tr ("ATHENA — Slideshow"));
    setAttribute (Qt::WA_DeleteOnClose);
    setFocusPolicy (Qt::StrongFocus);
    setMouseTracking (true);
    setMinimumSize (400, 260);
    // The surface is painted explicitly below. A style sheet on the top-level
    // QWidget cascades into child QInputDialogs: it made their backgrounds
    // dark while their inherited label/button text remained dark as well.
    // Keep native dialog palettes intact instead of theming the whole subtree.
    resize (1280, 720);
    canvas_= new QTMSlideCanvas (this);
    canvas_->setClearColor (playbackBackdrop);
    if (canvas_->status () == QQuickWidget::Error)
      throw std::runtime_error ("Could not load slideshow compositor");
    canvas_->setGeometry (rect ());
    canvas_->hide ();
    connect (&motion_, &QVariantAnimation::valueChanged, this, [this] (const QVariant& value) {
      if (transitionRunning_) canvas_->setProgress (value.toReal ());
      else { elapsed_= value.toInt (); showMotionState (false); }
    });
    connect (&motion_, &QVariantAnimation::finished, this, [this] {
      if (transitionRunning_) {
        transitionRunning_= false;
        canvas_->setProgress (1);
        if (timeline_ && !timeline_->batches ().empty () && timeline_->batches ()[0].automatic) startBatch ();
      }
      else {
        ++completed_; elapsed_= -1; showMotionState ();
      }
      broadcastPresenter ();
    });
    resizeDebounce_.setSingleShot (true);
    resizeDebounce_.setInterval (180);
    connect (&resizeDebounce_, &QTimer::timeout, this, [this] {
      // Large-page recordings are generated only once the window size settles.
      if (pendingPage_ < 0) pollFrames ();
    });
    makeControls ();
    if (!rehearsal.empty ()) {
      setWindowTitle (tr ("ATHENA - Rehearsal"));
      rehearsal_= std::make_unique<QTMRehearsalSession> (std::move (rehearsal));
      clock_= new RehearsalClock (this, [this] (const QString& command) {
        presenterAction (command, {});
      });
      clock_->refresh (0, 0, false);
    }
    poll_.setInterval (60);
    connect (&poll_, &QTimer::timeout, this, [this] {
      if (!resizeDebounce_.isActive ()) pollFrames ();
      // Only metadata changes between frames; the images are shared QImages.
      // The PWA serves them from its own thread-safe snapshot.
      broadcastPresenter ();
    });
    poll_.start ();
    if (slideshow_setting ("slideshow display", "fullscreen") ==
        QStringLiteral ("window")) showNormal ();
    else showFullScreen ();
    presenter_windows.append (this);
    activateWindow ();
    setFocus (Qt::OtherFocusReason);
    showControlsAt (QPoint (width ()/2, height ()/2));
    pollFrames ();
    broadcastPresenter ();
  }

  athena_actor_id actorId () const { return actor_; }

  QTMSlideshowState playbackState () const {
    const auto elapsed= rehearsal_ ? rehearsal_->elapsed () :
      pausedTimeMs_ + (presenterTimerPaused_ ? 0 : presenterTimer_.elapsed ());
    return {true, pageLoaded_, finished_, bool (rehearsal_), presenterTimerPaused_,
      motion_.state () == QAbstractAnimation::Running, page_+1, count_,
      completed_ + (elapsed_ >= 0 ? 1 : 0), timeline_ ? int (timeline_->batches ().size ()) : 0,
      elapsed, rehearsal_ ? rehearsal_->current () : 0};
  }

  bool presenterAction (const QString& command, const QJsonObject& args) {
    if (command == QStringLiteral ("next")) next ();
    else if (command == QStringLiteral ("previous"))
      previous ();
    else if (command == QStringLiteral ("first")) go (0);
    else if (command == QStringLiteral ("last")) go (count_-1);
    else if (command == QStringLiteral ("jump")) {
      const int index= args.value ("page").toInt ()-1;
      if (index < 0 || index >= count_) return false;
      go (index);
    }
    else if (command == QStringLiteral ("black")) {
      blackout_= !blackout_;
      update ();
    }
    else if (command == QStringLiteral ("pointer")) {
      pointerPosition_= QPointF (args.value ("x").toDouble (),
                                args.value ("y").toDouble ());
      pointerVisible_= true;
      update ();
    }
    else if (command == QStringLiteral ("pointer-hide")) {
      pointerVisible_= false;
      update ();
    }
    else if (command == QStringLiteral ("restart_slide")) {
      if (rehearsal_) rehearsal_->discardVisit ();
      go (page_);
    }
    else if (command == QStringLiteral ("timer-reset")) {
      if (rehearsal_) {
        return !pageLoaded_ || presenterAction ("restart_slide", {});
      }
      presenterTimer_.restart ();
      pausedTimeMs_= 0;
      presenterTimerPaused_= false;
    }
    else if (command == QStringLiteral ("timer-pause")) {
      if (rehearsal_) rehearsal_->setPaused (!presenterTimerPaused_);
      else if (!presenterTimerPaused_) pausedTimeMs_+= presenterTimer_.elapsed ();
      else presenterTimer_.restart ();
      presenterTimerPaused_= !presenterTimerPaused_;
    }
    else if (command == QStringLiteral ("end")) {
      close ();
      return true;
    }
    else return false;
    broadcastPresenter ();
    return true;
  }

  void acceptScene (athena_actor_id actor, athena_view_id view,
                    std::uint64_t session, std::uint64_t serial, int index,
                    QSize requested, std::shared_ptr<const QTMSlideScene> scene) {
    if (actor != actor_ || view != view_ || session != session_ ||
        serial != pendingSerial_ || index != pendingPage_) return;
    images_.insert (index, {scene->full, requested, scene});
    pendingPage_= -1;
    if (index == page_) enterScene (std::move (scene));
    update ();
    syncPanorama ();
    broadcastPresenter ();
  }
};

} // namespace

void qtm_slideshow_accept_scene (athena_actor_id actor, athena_view_id view,
  std::uint64_t session, std::uint64_t serial, int index, QSize requested,
  std::shared_ptr<const QTMSlideScene> scene) {
  for (auto& window: presenter_windows)
    if (window) window->acceptScene (actor, view, session, serial, index, requested, scene);
}

bool qtm_slideshow_available (athena_view_id view) {
  const auto* endpoint= find_actor_ui_endpoint (view);
  if (!endpoint) return false;
  const auto document= endpoint->document_menu_state ();
  const auto& mode= document.page_rendering;
  return document.ready && (mode == "beamer" || mode == "slideshow" ||
    mode == "paper" || mode == "book" || mode == "panorama");
}

static QTMSlideshowWindow*
openPresenter (athena_actor_id actor, athena_view_id view, QTMSlideshowPlan plan) {
  return new QTMSlideshowWindow (actor, view, plan.count, plan.initial,
    std::move (plan.sections), std::move (plan.targets), std::move (plan.rehearsal));
}

void
qtm_slideshow_open (athena_actor_id actor, athena_view_id view, QTMSlideshowPlan plan) {
  if (actor == ATHENA_NO_ACTOR || view == ATHENA_NO_VIEW || plan.count < 1)
    return;
  // Explicitly separate top-level window. Never reparent or replace the
  // original Buffer Editor, which remains a normal editable document.
  try { openPresenter (actor, view, std::move (plan)); }
  catch (const std::exception& failure) {
    QMessageBox::warning (QApplication::activeWindow (), "Slideshow", QString::fromUtf8 (failure.what ()));
  }
}

QTMSlideshowState
qtm_slideshow_control (athena_actor_id actor, const QString& command, int page,
                       athena_view_id view, QTMSlideshowPlan plan) {
  QPointer<QTMSlideshowWindow> window;
  for (auto it= presenter_windows.crbegin (); it != presenter_windows.crend (); ++it)
    if (*it && (*it)->actorId () == actor) { window= *it; break; }
  if (command == "get") return window ? window->playbackState () : QTMSlideshowState {};
  if (command == "start" || command == "rehearse") {
    if (window) throw std::logic_error ("This buffer is already presenting");
    if (!plan.count || !qtm_slideshow_available (view))
      throw std::logic_error ("No playable pages in this view");
    return openPresenter (actor, view, std::move (plan))->playbackState ();
  }
  if (!window) throw std::logic_error ("No slideshow for this buffer");
  const auto state= window->playbackState ();
  if (!state.loaded && (command == "next" || command == "previous" || command == "restart_slide"))
    throw std::logic_error ("Page is loading; wait for loaded before navigating");
  if (command == "pause" || command == "resume") {
    if (state.paused != (command == "pause")) window->presenterAction ("timer-pause", {});
  }
  else if (!window->presenterAction (command, {{"page", page}}))
    throw std::invalid_argument ("Invalid playback command or page");
  // Closing removes the window synchronously, before WA_DeleteOnClose runs.
  return window && presenter_windows.contains (window) ? window->playbackState () : QTMSlideshowState {};
}

void
qtm_slideshow_presenter_action (const QString& command,
                                 const QJsonObject& arguments) {
  for (int i=presenter_windows.size ()-1; i>=0; --i)
    if (presenter_windows[i] && presenter_windows[i]->isVisible ()) {
      presenter_windows[i]->presenterAction (command, arguments);
      return;
    }
  if (command == QStringLiteral ("start")) {
    QTMCommandRegistry& commands= QTMCommandRegistry::instance ();
    QTMMainTabWindow* shell= QTMMainTabWindow::topTabWindow ();
    if (shell && commands.initialize ())
      (void) commands.execute (QStringLiteral ("view.slideshow-from-current"),
                               commands.captureContext (shell, nullptr));
  }
}
