// Last rehearsal per open buffer. The timeline follows visits; rows follow the deck.
#include "UI/Qt/Document/QTMRehearsal.hpp"
#include "UI/Qt/Document/QTMDocumentIdentity.hpp"
#include "UI/Qt/Shell/QTMMainTabWindow.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include "App/Runtime/buffer_actor.hpp"
#include "App/Runtime/buffer_name_catalog.hpp"

#include <DockWidget.h>
#include <QApplication>
#include <QHelpEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QSet>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QToolTip>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace {
namespace timing= athena::rehearsal;
QHash<athena_actor_id, QList<QImage>> previews;

QString pageLabel (const timing::page& page) {
  const auto title= QString::fromStdString (page.title).simplified ();
  if (page.level) return title.isEmpty () ? QObject::tr ("Section") : title;
  if (title.isEmpty ()) return QObject::tr ("Slide %1").arg (page.number);
  return QStringLiteral ("%1.  %2").arg (page.number).arg (title);
}

class VisitBar final: public QWidget {
  struct Segment {
    int index;
    qint64 start, end;
    QColor color;
    QString label;
  };
  QList<Segment> segments;
  qint64 total= 0;

  const Segment* at (int x) const {
    if (!total || !width ()) return nullptr;
    const auto t= total*x/width ();
    for (const auto& s: segments) if (t < s.end) return &s;
    return nullptr;
  }
  bool event (QEvent* e) override {
    if (e->type () == QEvent::ToolTip) {
      auto* help= static_cast<QHelpEvent*> (e);
      if (auto* s= at (help->pos ().x ())) {
        QToolTip::showText (help->globalPos (), tr ("%1\n%2 - %3  (%4)")
          .arg (s->label, rehearsal_duration (s->start), rehearsal_duration (s->end),
                rehearsal_duration (s->end-s->start)), this);
        return true;
      }
    }
    return QWidget::event (e);
  }
  void mousePressEvent (QMouseEvent* e) override {
    if (e->button () == Qt::LeftButton)
      if (auto* s= at (e->pos ().x ())) activate (s->index);
  }
  void paintEvent (QPaintEvent*) override {
    QPainter p (this);
    if (!total) return;
    for (const auto& s: segments) {
      const int x= s.start*width ()/total;
      const int w= s.end*width ()/total-x;
      p.fillRect (x, 0, w-(w > 2), height (), s.color);
    }
  }
public:
  std::function<void(int)> activate;
  VisitBar () {
    setFixedHeight (20);
    setCursor (Qt::PointingHandCursor);
    setAccessibleName (tr ("Rehearsal timeline"));
  }
  void replace (const timing::report& report) {
    static const QColor colors[]= {QColor ("#3280bd"), QColor ("#109481"),
      QColor ("#cd7335"), QColor ("#9060bc"), QColor ("#bf5279")};
    segments.clear ();
    total= 0;
    QList<int> groups;
    int group= 0;
    for (const auto& page: report.pages) {
      if (page.level == 1) ++group;
      groups.append (group);
    }
    for (const auto& visit: report.visits) {
      const int i= visit.page;
      const auto color= colors[(group ? groups[i] : i) % std::size (colors)];
      segments.append (Segment {i, total, total+visit.duration, color, pageLabel (report.pages[i])});
      total+= visit.duration;
    }
    update ();
  }
};

enum RowRole { Page= Qt::UserRole, Image, Duration, Detail, Fraction, BarColor };

class SlideDelegate final: public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint (const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    if (index.parent ().isValid ()) return QStyledItemDelegate::sizeHint (option, index);
    return {0, std::max (74, 2*option.fontMetrics.height ()+30)};
  }
  void paint (QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& index) const override {
    if (index.parent ().isValid ()) {
      QStyledItemDelegate::paint (p, opt, index);
      return;
    }
    QStyleOptionViewItem base= opt;
    initStyleOption (&base, index);
    base.text.clear ();
    auto* style= opt.widget ? opt.widget->style () : QApplication::style ();
    style->drawControl (QStyle::CE_ItemViewItem, &base, p, opt.widget);
    p->save ();
    p->setClipRect (opt.rect);
    auto box= opt.rect.adjusted (3, 6, -8, -6);
    const int w= std::min (98, box.width ()/3);
    const QImage image= qvariant_cast<QImage> (index.data (Image));
    const QRect thumb (box.left (), box.top (), w, box.height ());
    if (!image.isNull ()) {
      QRect dest (QPoint (), image.size ().scaled (thumb.size (), Qt::KeepAspectRatio));
      dest.moveCenter (thumb.center ());
      p->setRenderHint (QPainter::SmoothPixmapTransform);
      p->drawImage (dest, image);
    }
    else p->fillRect (thumb, opt.palette.midlight ());
    box.setLeft (thumb.right ()+10);
    const bool selected= opt.state & QStyle::State_Selected;
    p->setPen (opt.palette.color (selected ? QPalette::HighlightedText : QPalette::Text));
    p->setFont (opt.font);
    const auto fm= opt.fontMetrics;
    p->drawText (box, Qt::AlignTop | Qt::AlignLeft,
                 fm.elidedText (index.data ().toString (), Qt::ElideRight, box.width ()));
    const auto duration= index.data (Duration).toString ();
    p->drawText (box, Qt::AlignBottom | Qt::AlignRight, duration);
    const int room= box.width ()-fm.horizontalAdvance (duration)-8;
    if (room > 0) p->drawText (box, Qt::AlignBottom | Qt::AlignLeft,
      fm.elidedText (index.data (Detail).toString (), Qt::ElideRight, room));
    QRect track (box.left (), box.center ().y ()-3, box.width (), 7);
    p->fillRect (track, opt.palette.mid ());
    track.setWidth (qRound (track.width ()*index.data (Fraction).toDouble ()));
    p->fillRect (track, index.data (BarColor).value<QColor> ());
    p->restore ();
  }
};

class RehearsalPane final: public QWidget {
  athena_actor_id actor= ATHENA_NO_ACTOR;
  QPointer<QWidget> document;
  QSpinBox* target= new QSpinBox;
  QLabel* summary= new QLabel;
  VisitBar* timeline= new VisitBar;
  QTreeWidget* rows= new QTreeWidget;

  void jump (int index) {
    const auto identity= qtm_last_active_document_identity (QTMMainTabWindow::topTabWindow ());
    if (!identity.has_view () || identity.actor != actor) return;
    const auto result= timing::latest (actor);
    if (!result.run) return;
    const auto& id= result.run->pages[index].id;
    (void) buffer_actor::try_submit_to (actor, actor_command_kind::activate_thumbnail_page,
      identity.view, ATHENA_NO_BLOB, ATHENA_NO_BLOB, EXECUTION_CAPABILITY_BUFFER,
      index, id.empty () ? 0 : std::hash<std::string> {} (id));
  }

  void display () {
    const auto result= timing::latest (actor);
    const QSignalBlocker block (target);
    target->setEnabled (actor != ATHENA_NO_ACTOR);
    target->setValue (result.minutes);
    rows->clear ();
    const bool available= bool (result.run);
    timeline->setVisible (available);
    rows->setVisible (available);
    if (!available) {
      summary->setText (tr ("No rehearsal for this document yet."));
      return;
    }

    const auto& report= *result.run;
    timeline->replace (report);
    const auto images= previews.value (actor);
    const int count= report.pages.size ();
    const qint64 total= report.total, slideTime= report.slide_time;
    const int seen= report.seen, slides= report.slides;
    QString stats= tr ("Total %1").arg (rehearsal_duration (total));
    if (!report.complete) stats+= tr ("  (partial)");
    const qint64 budget= result.minutes*60000LL;
    if (budget) stats+= total > budget ? tr ("  %1 over").arg (rehearsal_duration (total-budget)) :
                                       tr ("  %1 left").arg (rehearsal_duration (budget-total));
    stats+= tr ("\n%1 / %2 slides").arg (seen).arg (slides);
    if (seen) stats+= tr ("    Average %1").arg (rehearsal_duration (slideTime/seen));
    summary->setText (stats);

    qint64 longest= 1;
    for (const auto& t: report.times) longest= std::max<qint64> (longest, t.duration);
    const auto allowance= budget/std::max (1, slides);
    for (int i=0; i<count; ++i) {
      const auto& page= report.pages[i];
      const auto time= report.times[i].duration;
      const auto& visits= report.times[i].visits;
      auto* item= new QTreeWidgetItem (rows);
      item->setText (0, pageLabel (page));
      item->setData (0, Page, i);
      item->setData (0, Image, images.value (i));
      item->setData (0, Fraction, double (time)/longest);
      QColor color ("#168f80");
      if (allowance && !page.level && time > allowance)
        color= time > 1.5*allowance ? QColor ("#cf4948") : QColor ("#da8c22");
      item->setData (0, BarColor, color);
      const QString elapsed= visits.empty () ? tr ("Not visited") : rehearsal_duration (time);
      item->setData (0, Duration, elapsed);
      QString detail;
      if (page.level) detail= tr ("Section %1").arg (rehearsal_duration (report.times[i].section));
      else if (visits.size () > 1) detail= tr ("%1 visits").arg (visits.size ());
      item->setData (0, Detail, detail);
      item->setToolTip (0, pageLabel (page)+"\n"+elapsed+"  "+detail);
      item->setData (0, Qt::AccessibleTextRole, pageLabel (page)+" "+elapsed+" "+detail);
      int ordinal= 0;
      for (int v: visits) {
        const auto& visit= report.visits[v];
        auto* parent= item;
        if (visits.size () > 1) {
          parent= new QTreeWidgetItem (item);
          parent->setText (0, tr ("Visit %1    %2").arg (++ordinal).arg (rehearsal_duration (visit.duration)));
        }
        if (page.steps.size () > 1)
          for (size_t s=0; s<visit.steps.size (); ++s) {
            auto* child= new QTreeWidgetItem (parent);
            child->setText (0, rehearsal_duration (visit.steps[s])+"    "+QString::fromStdString (page.steps[s]));
            child->setToolTip (0, child->text (0));
          }
      }
    }
  }

public:
  void refresh (bool force= false) {
    auto* shell= QTMMainTabWindow::topTabWindow ();
    QWidget* current= shell ? shell->lastActiveDocumentWidget () : nullptr;
    if (!force && document == current && (current || actor == ATHENA_NO_ACTOR)) return;
    document= current;
    actor= qtm_document_identity (current).actor;
    display ();
  }

  RehearsalPane () {
    auto* column= new QVBoxLayout (this);
    auto* top= new QHBoxLayout;
    top->addWidget (new QLabel (tr ("Target duration")));
    top->addStretch ();
    target->setRange (0, 1440);
    target->setSuffix (tr (" min"));
    target->setSpecialValueText (tr ("No target"));
    target->setKeyboardTracking (false);
    top->addWidget (target);
    column->addLayout (top);
    summary->setWordWrap (true);
    summary->setTextFormat (Qt::PlainText);
    column->addWidget (summary);
    column->addWidget (timeline);
    rows->setHeaderHidden (true);
    rows->setIndentation (16);
    rows->setItemDelegate (new SlideDelegate (rows));
    rows->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
    rows->setVerticalScrollMode (QAbstractItemView::ScrollPerPixel);
    column->addWidget (rows, 1);
    column->setAlignment (Qt::AlignTop);
    timeline->activate= [this] (int index) {
      rows->setCurrentItem (rows->topLevelItem (index));
      jump (index);
    };
    connect (rows, &QTreeWidget::itemClicked, this, [this] (QTreeWidgetItem* item) {
      if (!item->parent ()) jump (item->data (0, Page).toInt ());
    });
    connect (target, &QSpinBox::valueChanged, this, [this] (int value) {
      timing::set_target (actor, value);
      display ();
    });
    auto* timer= new QTimer (this);
    connect (timer, &QTimer::timeout, this, [this] {
      if (isVisible ()) refresh ();
      if (previews.isEmpty ()) return;
      QSet<athena_actor_id> alive;
      for (const auto& entry: published_buffer_metadata ()) alive.insert (entry.second.actor_id);
      previews.removeIf ([&] (auto it) { return !alive.contains (it.key ()); });
    });
    timer->start (500);
  }
};
QPointer<RehearsalPane> pane;
QPointer<ads::CDockWidget> dock;
} // namespace

void rehearsal_pane_show () {
  if (qt_defer_to_main_thread (rehearsal_pane_show)) return;
  auto* shell= QTMMainTabWindow::topTabWindow ();
  if (!shell || !shell->dockManager ()) return;
  if (!dock) {
    pane= new RehearsalPane;
    dock= new ads::CDockWidget ("Rehearsal");
    dock->setObjectName ("athena-rehearsal-pane");
    dock->resize (390, 600);
    dock->setWidget (pane);
    dock->setFeature (ads::CDockWidget::DockWidgetDeleteOnClose, false);
  }
  shell->showAdsDockWidget (dock, ads::RightDockWidgetArea);
  pane->refresh (true);
}

void rehearsal_finished (athena_actor_id actor, timing::report report, QList<QImage> images) {
  bool open= false;
  for (const auto& entry: published_buffer_metadata ())
    if (entry.second.actor_id == actor) open= true;
  if (!open) return;
  previews.insert (actor, std::move (images));
  timing::publish (actor, std::move (report));
  QTimer::singleShot (0, qApp, rehearsal_pane_show);
}
