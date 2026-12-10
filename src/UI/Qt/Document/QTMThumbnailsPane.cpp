/******************************************************************************
* MODULE     : QTMThumbnailsPane.cpp
* DESCRIPTION: Nonblocking page thumbnails for paginated presentation modes
******************************************************************************/
#include "UI/Qt/Document/QTMThumbnailsPane.hpp"
#include "UI/Qt/Document/QTMDocumentIdentity.hpp"
#include "UI/Qt/Shell/QTMMainTabWindow.hpp"
#include "UI/Qt/Shell/QTMWindow.hpp"
#include "UI/Qt/Widgets/QTMWidget.hpp"
#include "UI/Qt/Toolkit/qt_actor_widget.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include "App/Runtime/buffer_actor.hpp"
#include "renderer.hpp"

#include <DockWidget.h>
#include <QApplication>
#include <QClipboard>
#include <QHideEvent>
#include <QLabel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QToolButton>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace {
QTMThumbnailsPane* pane_widget= nullptr;
ads::CDockWidget* pane_dock= nullptr;
constexpr const char* slide_clipboard_mime= "application/x-athena-slide-page+xml";

constexpr int previewInset= 6;
constexpr int previewPixmapRole= Qt::UserRole + 1;

int preview_width (const QListWidget* list) {
  return std::max (1, list->viewport ()->width () - 2*(list->spacing () + previewInset));
}

// Bound backing textures independently of their on-screen size.
constexpr int maxRasterEdge= 2048;
QSize raster_size (const thumbnail_page_bounds& page, int width) {
  const QSizeF extent (page.x2 - page.x1, page.y2 - page.y1);
  return extent.scaled (width, maxRasterEdge, Qt::KeepAspectRatio).toSize ().expandedTo (QSize (1, 1));
}

class thumbnail_list final: public QListWidget {
public:
  using QListWidget::QListWidget;
protected:
  void resizeEvent (QResizeEvent* event) override {
    QListWidget::resizeEvent (event);
    if (event->size ().width () != event->oldSize ().width ()) scheduleDelayedItemsLayout ();
  }
};

class thumbnail_item_delegate final: public QStyledItemDelegate {
  QListWidget* list;
  QSize previewSize (const QModelIndex& index) const {
    const int width= preview_width (list);
    return QSize (width, std::max (1, qRound (width * index.data (Qt::UserRole).toDouble ())));
  }
public:
  explicit thumbnail_item_delegate (QListWidget* view): QStyledItemDelegate (view), list (view) {}

  QSize sizeHint (const QStyleOptionViewItem& option,
                  const QModelIndex& index) const override {
    return previewSize (index) + QSize (2*previewInset, option.fontMetrics.height () + 12);
  }

  void paint (QPainter* painter, const QStyleOptionViewItem& option,
              const QModelIndex& index) const override {
    painter->save ();
    painter->setClipRect (option.rect);
    const QSize size= previewSize (index);
    const QRect imageArea (QPoint (option.rect.x () + (option.rect.width () - size.width ())/2,
                                   option.rect.y () + 4), size);
    const QPixmap preview= index.data (previewPixmapRole).value<QPixmap> ();
    if (!preview.isNull ()) {
      painter->setRenderHint (QPainter::SmoothPixmapTransform);
      painter->drawPixmap (imageArea, preview, preview.rect ());
    }

    const QString caption= index.data (Qt::DisplayRole).toString ();
    const QFontMetrics metrics (option.font);
    const int textTop= imageArea.bottom () + 3;
    const QRect textRect (
      option.rect.left () + 6, textTop, option.rect.width () - 12,
      metrics.height () + 4);
    painter->setFont (option.font);
    if (option.state.testFlag (QStyle::State_Selected)) {
      const int highlightWidth= std::min (
        textRect.width (), metrics.horizontalAdvance (caption) + 18);
      const QRect highlight (
        textRect.center ().x () - highlightWidth/2, textRect.top (),
        highlightWidth, textRect.height ());
      painter->fillRect (highlight, option.palette.highlight ());
      painter->setPen (option.palette.highlightedText ().color ());
    }
    else painter->setPen (option.palette.text ().color ());
    painter->drawText (textRect, Qt::AlignHCenter | Qt::AlignVCenter,
                       metrics.elidedText (caption, Qt::ElideRight, textRect.width ()));
    painter->restore ();
  }
};

bool paginated (const std::string& mode) {
  return mode == "paper" || mode == "slideshow" ||
         mode == "book" || mode == "panorama";
}

void add_slide_types (QMenu* menu, const std::vector<actor_focus_choice_snapshot>& types) {
  for (const auto& type: types)
    menu->addAction (QString::fromStdString (type.label))->setData (
      QString::fromStdString (type.value));
}

void add_division_types (QMenu* menu) {
  for (const auto* label: {"Section", "Subsection", "Subsubsection"})
    menu->addAction (QObject::tr (label))->setData (QString::fromLatin1 (label).toLower ());
}

qt_actor_widget_rep* canvas_proxy (QTMMainTabWindow* shell) {
  if (!shell) return nullptr;
  QWidget* pane= shell->lastActiveDocumentWidget ();
  QTMWidget* canvas= qobject_cast<QTMWidget*> (pane);
  if (!canvas)
    if (auto* document= qobject_cast<QTMWindow*> (pane))
      canvas= document->editorCanvas ();
  return canvas ? dynamic_cast<qt_actor_widget_rep*> (canvas->tm_widget ()) : nullptr;
}
} // namespace

QTMThumbnailsPane::QTMThumbnailsPane (QWidget* parent): QWidget (parent),
    list (new thumbnail_list (this)), message (new QLabel (this)),
    newSlide (new QToolButton (this)),
    timer (new QTimer (this)) {
  setObjectName ("athenaThumbnailsContent");
  auto* layout= new QVBoxLayout (this);
  layout->setContentsMargins (4, 4, 4, 4);
  message->setAlignment (Qt::AlignCenter);
  message->setWordWrap (true);
  message->setText (tr ("Switch to Continuous, Book, Panorama, or Slideshow "
                        "to view page thumbnails."));
  layout->addWidget (message);
  list->setObjectName ("athenaThumbnailsList");
  list->setViewMode (QListView::ListMode);
  list->setFlow (QListView::TopToBottom);
  list->setWrapping (false);
  list->setHorizontalScrollBarPolicy (Qt::ScrollBarAlwaysOff);
  list->setMovement (QListView::Static);
  list->setUniformItemSizes (false);
  list->setItemDelegate (new thumbnail_item_delegate (list));
  // The delegate paints the image itself. Do not give the view a fixed
  // portrait-sized icon that could inflate a wide screen's row height.
  list->setSpacing (4);
  list->setSelectionMode (QAbstractItemView::SingleSelection);
  list->hide ();
  layout->addWidget (list, 1);
  newSlide->setObjectName ("athenaNewSlideButton");
  newSlide->setText (tr ("New slide"));
  newSlide->setToolButtonStyle (Qt::ToolButtonTextBesideIcon);
  newSlide->setIcon (QIcon::fromTheme (QStringLiteral ("list-add")));
  newSlide->setPopupMode (QToolButton::MenuButtonPopup);
  auto* kinds= new QMenu (newSlide);
  connect (kinds, &QMenu::aboutToShow, this, [this, kinds] {
    kinds->clear ();
    auto* proxy= canvas_proxy (QTMMainTabWindow::topTabWindow ());
    if (!proxy || proxy->view_id () != view) return;
    add_slide_types (kinds, proxy->document_menu_state ().slide_types);
    for (auto* action: kinds->actions ())
      connect (action, &QAction::triggered, this, [this, action] {
          if (available && slideshow && writable)
            (void) thumbnails_slide_action (actor, view,
              slide_page_operation::insert_after, -1, 0, action->data ().toString ().toStdString ());
        });
    if (!kinds->isEmpty ()) kinds->addSeparator ();
    for (bool after: {false, true}) {
      auto* divisions= kinds->addMenu (after ? tr ("Insert section after slide") :
                                              tr ("Insert section before slide"));
      add_division_types (divisions);
      connect (divisions, &QMenu::triggered, this, [this, after] (QAction* action) {
        if (available && slideshow && writable)
          thumbnails_slide_action (actor, view, after ? slide_page_operation::division_after :
            slide_page_operation::division_before, -1, 0, action->data ().toString ().toStdString ());
      });
    }
  });
  newSlide->setMenu (kinds);
  newSlide->hide ();
  layout->addWidget (newSlide);
  connect (newSlide, &QToolButton::clicked, this, [this] {
    if (available && slideshow && writable)
      (void) thumbnails_slide_action (
        actor, view, slide_page_operation::insert_after);
  });
  // QAbstractScrollArea dispatches viewport context-menu events through the
  // item view. Its signal position is already in viewport coordinates.
  list->setContextMenuPolicy (Qt::CustomContextMenu);
  connect (list, &QWidget::customContextMenuRequested,
           this, [this] (const QPoint& pos) {
    if (!available || !slideshow) return;
    QListWidgetItem* item= list->itemAt (pos);
    if (!item) return;
    const int row= list->row (item);
    const int index= pages[row].slide;
    const athena_actor_id targetActor= actor;
    const athena_view_id targetView= view;
    using op= slide_page_operation;
    QMenu menu (this);
    QHash<QAction*, op> commands;
    auto action= [&] (const QString& label, op cmd, bool enabled) {
      auto* a= menu.addAction (label);
      a->setEnabled (enabled);
      commands.insert (a, cmd);
    };
    auto* proxy= canvas_proxy (QTMMainTabWindow::topTabWindow ());
    if (!proxy || proxy->view_id () != targetView) return;
    const auto types= proxy->document_menu_state ().slide_types;
    if (pages[row].division) {
      if (!writable) return;
      auto* levels= menu.addMenu (tr ("Section level"));
      add_division_types (levels);
      for (auto* a: levels->actions ()) commands.insert (a, op::retype_division);
    }
    else {
      const auto* offer= QApplication::clipboard ()->mimeData ();
      const bool paste= writable && offer && offer->hasFormat (slide_clipboard_mime);
      action (tr ("Copy"), op::copy, true);
      action (tr ("Paste before"), op::paste_before, paste);
      action (tr ("Paste after"), op::paste_after, paste);
      action (tr ("Duplicate"), op::duplicate, writable);
    }
    action (tr ("Move earlier"), op::move_previous, writable && row > 0);
    action (tr ("Move later"), op::move_next, writable && row+1 < pages.size ());
    menu.addSeparator ();
    for (bool after: {false, true}) {
      auto* choices= menu.addMenu (after ? tr ("Insert after") : tr ("Insert before"));
      choices->setEnabled (writable);
      const auto insert= after ? op::insert_after : op::insert_before;
      choices->addSection (tr ("Slide pages"));
      if (types.empty ()) commands.insert (choices->addAction (tr ("Slide")), insert);
      else {
        add_slide_types (choices, types);
        for (auto* a: choices->actions ()) if (!a->isSeparator ()) commands.insert (a, insert);
      }
      choices->addSection (tr ("Section markers"));
      const int firstMarker= choices->actions ().size ();
      add_division_types (choices);
      for (auto* a: choices->actions ().mid (firstMarker))
        commands.insert (a, after ? op::division_after : op::division_before);
    }
    menu.addSeparator ();
    if (pages[row].division) action (tr ("Delete section marker"), op::erase_division, writable);
    else action (tr ("Delete slide"), op::erase, writable);
    auto* chosen= menu.exec (list->viewport ()->mapToGlobal (pos));
    if (!chosen || actor != targetActor || view != targetView) return;
    const auto cmd= commands.constFind (chosen);
    if (cmd != commands.cend ())
      thumbnails_slide_action (actor, view, *cmd, *cmd >= op::insert_before ? row : index,
                               0, chosen->data ().toString ().toStdString ());
  });
  connect (list, &QListWidget::itemClicked, this,
           [this] (QListWidgetItem* item) {
    activatePage (list->row (item));
  });
  connect (list->verticalScrollBar (), &QScrollBar::valueChanged,
           this, [this] { updateVisibleThumbnails (); }, Qt::QueuedConnection);
  timer->setInterval (300);
  connect (timer, &QTimer::timeout, this, [this] { refresh (); });
  timer->start ();
}

QSize QTMThumbnailsPane::sizeHint () const { return QSize (270, 600); }

void
QTMThumbnailsPane::hideEvent (QHideEvent* event) {
  // A dock hidden by ADS must stop producing raster work immediately. The
  // existing tiny cached images remain available when the pane is reopened.
  if (raster) raster->retire ();
  raster.reset ();
  newSlide->hide ();
  requestedPage= -1;
  QWidget::hideEvent (event);
}

void
QTMThumbnailsPane::resetDocument (athena_actor_id next, athena_view_id nextView) {
  if (raster) raster->retire ();
  raster.reset ();
  actor= next;
  view= nextView;
  signature= 0;
  styleSignature= 0;
  contentSignature= 0;
  slideshow= false;
  writable= false;
  activeSlide= -1;
  requestedPage= -1;
  layoutSettled.invalidate ();
  pages.clear ();
  highlightedPage= -1;
  cache.clear ();
  list->clear ();
}

bool
QTMThumbnailsPane::thumbnailIsCurrent (int index) const {
  const auto found= cache.constFind (index);
  if (found == cache.cend () || index < 0 || index >= pages.size ())
    return false;
  const QSize needed= raster_size (pages[index], rasterWidth);
  if (found->pixels.width () < needed.width () || found->pixels.height () < needed.height ())
    return false;
  if (!slideshow) return found->manifest_signature == signature;
  return found->style_signature == styleSignature &&
         found->content_signature == pages[index].content_signature;
}

void
QTMThumbnailsPane::reconcileRows (const QVector<thumbnail_page_bounds>& next, bool slides) {
  auto key= [slides] (const thumbnail_page_bounds& page, int index) {
    if (!slides) return std::uint64_t (index);
    return page.source_key ? page.source_key : page.content_signature;
  };
  if (slides == slideshow && next.size () == pages.size ()) {
    int i= 0;
    while (i<next.size () && key (next[i], i) == key (pages[i], i)) ++i;
    if (i == next.size ()) return;
  }

  QHash<std::uint64_t, QList<int>> oldRows;
  QVector<QListWidgetItem*> oldItems (pages.size ());
  for (int i=pages.size ()-1; i>=0; --i) {
    oldItems[i]= list->item (i);
    if (slides == slideshow) oldRows[key (pages[i], i)].append (i);
  }
  QVector<int> from (next.size (), -1);
  QVector<bool> retained (pages.size (), false);
  for (int i=0; i<next.size (); ++i) {
    auto old= oldRows.find (key (next[i], i));
    if (old != oldRows.end () && !old->isEmpty ()) {
      from[i]= old->takeLast ();
      retained[from[i]]= true;
    }
  }
  for (int i=pages.size ()-1; i>=0; --i)
    if (!retained[i]) delete list->takeItem (i);

  QHash<int, cached_thumbnail> carried;
  int highlight= -1;
  for (int i=0; i<next.size (); ++i) {
    const int old= from[i];
    if (old < 0) {
      auto* item= new QListWidgetItem;
      item->setTextAlignment (Qt::AlignHCenter);
      list->insertItem (i, item);
      continue;
    }
    auto* item= oldItems[old];
    if (list->item (i) != item)
      list->insertItem (i, list->takeItem (list->row (item)));
    if (auto image= cache.constFind (old); image != cache.cend ())
      carried.insert (i, *image);
    if (old == highlightedPage) highlight= i;
  }
  highlightedPage= highlight;
  cache.swap (carried);
}

void
QTMThumbnailsPane::acceptManifest (athena_view_id target, owned_actor_blob blob) {
  if (!blob || target != view ||
      blob.size () < sizeof (thumbnail_manifest_header)) return;
  thumbnail_manifest_header header;
  std::memcpy (&header, blob.data (), sizeof (header));
  if (header.count > (blob.size () - sizeof (header)) /
                       sizeof (thumbnail_page_bounds)) return;
  if (header.signature == signature) return;
  const bool slides= (header.flags & THUMBNAIL_MANIFEST_SLIDES) != 0;
  QVector<thumbnail_page_bounds> next (header.count);
  if (header.count)
    std::memcpy (next.data (), blob.data () + sizeof (header),
                 next.size () * sizeof (thumbnail_page_bounds));
  reconcileRows (next, slides);
  pages.swap (next);
  signature= header.signature;
  styleSignature= header.style_signature;
  contentSignature= header.content_signature;
  slideshow= slides;
  newSlide->setVisible (available && slideshow);
  activeSlide= slides ? int (header.active_page) : -1;
  requestedPage= -1;
  layoutSettled.start ();
  // An invalidated image is still the best available image. Leave it displayed
  // until RenderService delivers its replacement, without a blank intermediate
  // frame. Freshness is tracked separately from the cached image above.
  for (int i=0; i<pages.size (); ++i) {
    const auto& page= pages[i];
    const double aspect= page.x2 > page.x1 ? double (page.y2-page.y1)/(page.x2-page.x1) : 1.0;
    QListWidgetItem* item= list->item (i);
    if (!slides) item->setText (tr ("Page %1").arg (i+1));
    item->setData (Qt::UserRole, aspect);
  }
  if (available) {
    message->setVisible (pages.isEmpty ());
    list->setVisible (!pages.isEmpty ());
  }
  if (slides) {
    const size_t offset= sizeof (header) + pages.size () * sizeof (thumbnail_page_bounds);
    const auto titles= offset == blob.size () ? QJsonObject () :
      QJsonDocument::fromJson (QByteArray::fromRawData (
        reinterpret_cast<const char*> (blob.data () + offset), blob.size ()-offset)).object ();
    for (int i=0; i<pages.size (); ++i) {
      const int level= pages[i].division;
      const QString label= level == 1 ? tr ("Section") : level == 2 ? tr ("Subsection") :
        level == 3 ? tr ("Subsubsection") : tr ("Slide %1").arg (pages[i].slide+1);
      const QString caption= level ? label + ": " + titles.value (QString::number (i)).toString () : label;
      list->item (i)->setText (caption);
      list->item (i)->setToolTip (caption);
    }
  }
  message->setText (pages.isEmpty () ? tr ("Waiting for paginated layout…") : QString ());
  updateVisibleThumbnails ();
}

void
QTMThumbnailsPane::highlightViewportPage (
    const actor_viewport_snapshot& viewport, double zoom) {
  if (pages.isEmpty () || !std::isfinite (zoom) || zoom <= 0) return;
  const double mag= zoom / std_shrinkf;
  const double x= (double (viewport.visible_x1) + viewport.visible_x2) /
                  (2.0 * mag);
  const double y= (double (viewport.visible_y1) + viewport.visible_y2) /
                  (2.0 * mag);
  int best= -1;
  double distance= std::numeric_limits<double>::infinity ();
  for (int i=0; i<pages.size (); ++i) {
    const auto& page= pages[i];
    const double dx= x < page.x1 ? page.x1-x :
                     x > page.x2 ? x-page.x2 : 0;
    const double dy= y < page.y1 ? page.y1-y :
                     y > page.y2 ? y-page.y2 : 0;
    const double score= dx*dx + dy*dy;
    if (score < distance) { distance= score; best= i; }
  }
  if (best != highlightedPage) {
    if (highlightedPage >= 0 && highlightedPage < list->count ())
      list->item (highlightedPage)->setSelected (false);
    highlightedPage= best;
    if (best >= 0) {
      list->item (best)->setSelected (true);
      list->scrollToItem (list->item (best), QAbstractItemView::EnsureVisible);
    }
  }
}

void
QTMThumbnailsPane::updateVisibleThumbnails () {
  if (!available || pages.isEmpty () || !list->isVisible ()) return;
  const int width= std::clamp (qRound (preview_width (list) * list->devicePixelRatioF ()), 1, maxRasterEdge);
  if (width != rasterWidth) {
    rasterWidth= width;
    layoutSettled.start ();
  }
  const int top= -320;
  const int bottom= list->viewport ()->height () + 320;
  // Locate nearby rows without walking every thumbnail on each timer tick.
  int lo= 0, hi= pages.size ();
  while (lo < hi) {
    const int mid= lo + (hi-lo)/2;
    if (list->visualItemRect (list->item (mid)).bottom () < top)
      lo= mid + 1;
    else hi= mid;
  }
  int next= -1;
  for (int i=lo; i<pages.size (); ++i) {
    auto* item= list->item (i);
    if (list->visualItemRect (item).top () > bottom) break;
    if (pages[i].x2 > pages[i].x1 && pages[i].y2 > pages[i].y1 &&
        !thumbnailIsCurrent (i) && i != requestedPage) {
      next= i;
      break;
    }
  }
  // Source edits can produce consecutive new layouts while the user types.
  // Do not enqueue page recording behind interactive edits until the current
  // layout has remained stable; rasterization itself stays on RenderService.
  if (requestedPage < 0 && next >= 0 && raster &&
      (!layoutSettled.isValid () || layoutSettled.elapsed () >= 500)) {
    const QSize pixels= raster_size (pages[next], rasterWidth);
    if (buffer_actor::try_submit_to (
          actor, actor_command_kind::request_thumbnail_raster, view,
          ATHENA_NO_BLOB, ATHENA_NO_BLOB, EXECUTION_CAPABILITY_BUFFER,
          static_cast<std::uint64_t> (next), signature, raster->id (),
          pixels.width (), pixels.height ())) {
      requestedPage= next;
      requestAge.start ();
    }
  }
}

void
QTMThumbnailsPane::refresh () {
  if (!isVisible ()) return;
  QTMMainTabWindow* shell= QTMMainTabWindow::topTabWindow ();
  const auto identity= qtm_last_active_document_identity (shell);
  if (!identity.has_view ()) {
    if (actor != ATHENA_NO_ACTOR) resetDocument (ATHENA_NO_ACTOR, ATHENA_NO_VIEW);
    available= false;
    list->hide ();
    newSlide->hide ();
    message->setText (tr ("Open a document to view thumbnails."));
    message->show ();
    return;
  }
  if (actor != identity.actor || view != identity.view)
    resetDocument (identity.actor, identity.view);
  auto* proxy= canvas_proxy (shell);
  const bool nowAvailable= proxy && proxy->view_id () == view &&
                             paginated (proxy->document_menu_state ().page_rendering);
  writable= proxy && proxy->editor_command_state ().valid () &&
            !proxy->editor_command_state ().read_only ();
  if (nowAvailable != available) {
    available= nowAvailable;
    if (!available) {
      if (raster) raster->retire ();
      raster.reset ();
      requestedPage= -1;
      list->hide ();
      message->setText (tr ("Switch to Continuous, Book, Panorama, or Slideshow "
                            "to view page thumbnails."));
      message->show ();
    }
    else {
      list->setVisible (!pages.isEmpty ());
      message->setVisible (pages.isEmpty ());
      if (pages.isEmpty ())
        message->setText (tr ("Waiting for paginated layout…"));
    }
  }
  if (!available) return;
  newSlide->setVisible (slideshow);
  newSlide->setEnabled (writable);
  if (!raster) raster= QTMRenderConnection::create ();
  if (slideshow) {
    if (activeSlide != highlightedPage) {
      if (highlightedPage >= 0 && highlightedPage < list->count ())
        list->item (highlightedPage)->setSelected (false);
      highlightedPage= activeSlide;
      if (highlightedPage >= 0 && highlightedPage < list->count ()) {
        list->item (highlightedPage)->setSelected (true);
        list->scrollToItem (list->item (highlightedPage),
                            QAbstractItemView::EnsureVisible);
      }
    }
  }
  else highlightViewportPage (proxy->viewport_state (), identity.zoom_factor);

  // The UI scales the last complete frame while the replacement is prepared.
  if (raster) {
    auto frame= raster->acquireLatestFrame ();
    if (frame && frame.bufferGeneration () == signature) {
      const int index= int (frame.frameGeneration ())-1;
      if (index >= 0 && index < pages.size ()) {
        const QPixmap preview= QPixmap::fromImage (frame.image ().copy ());
        cache.insert (index, cached_thumbnail {
          preview.size (), styleSignature, pages[index].content_signature, signature});
        QListWidgetItem* item= list->item (index);
        // Replace the previous image directly, after the complete raster has
        // arrived. Never show an empty icon between source edits and frames.
        if (item) item->setData (previewPixmapRole, preview);
      }
      if (index == requestedPage) requestedPage= -1;
    }
  }
  if (requestedPage >= 0 && requestAge.isValid () && requestAge.elapsed () > 20000)
    requestedPage= -1;

  static int cycle= 0;
  if (++cycle % 3 == 0)
    (void) buffer_actor::try_submit_coalesced_to (
      actor, actor_command_kind::request_thumbnail_manifest, view,
      signature, signature != 0);
  updateVisibleThumbnails ();
}

void
QTMThumbnailsPane::activatePage (int page) {
  if (!available || page < 0 || page >= pages.size ()) return;
  (void) buffer_actor::try_submit_to (
    actor, actor_command_kind::activate_thumbnail_page, view,
    ATHENA_NO_BLOB, ATHENA_NO_BLOB, EXECUTION_CAPABILITY_BUFFER,
    static_cast<std::uint64_t> (page));
}

void
thumbnails_pane_show () {
  if (qt_defer_to_main_thread (thumbnails_pane_show)) return;
  auto* shell= QTMMainTabWindow::topTabWindow ();
  if (!shell || !shell->dockManager ()) return;
  if (!pane_widget) {
    pane_widget= new QTMThumbnailsPane;
    QObject::connect (pane_widget, &QObject::destroyed, [] {
      pane_widget= nullptr;
      pane_dock= nullptr;
    });
  }
  if (!pane_dock) {
    pane_dock= new ads::CDockWidget ("Thumbnails");
    pane_dock->setObjectName ("athena-thumbnails-pane");
    pane_dock->resize (280, 600);
    pane_dock->setWidget (pane_widget);
    pane_dock->setFeature (ads::CDockWidget::DockWidgetDeleteOnClose, false);
    QObject::connect (pane_dock, &QObject::destroyed, [] { pane_dock= nullptr; });
  }
  shell->showAdsDockWidget (pane_dock, ads::LeftDockWidgetArea);
  pane_widget->setFocus ();
}

void
thumbnails_pane_accept_manifest (athena_view_id view, athena_blob_id id) {
  owned_actor_blob blob= actor_blob_registry::instance ().take (id);
  if (pane_widget) pane_widget->acceptManifest (view, std::move (blob));
}

bool
thumbnails_slide_action (athena_actor_id actor, athena_view_id view,
                          slide_page_operation operation, int index,
                          std::uint64_t confirmed, std::string kind) {
  athena_blob_id payload= ATHENA_NO_BLOB;
  if ((!kind.empty () && (operation == slide_page_operation::insert_before ||
                          operation == slide_page_operation::insert_after)) ||
      operation == slide_page_operation::division_before || operation == slide_page_operation::division_after ||
      operation == slide_page_operation::retype_division) {
    auto reservation= actor_blob_registry::instance ().allocate (kind.size ());
    std::memcpy (reservation.data (), kind.data (), kind.size ());
    payload= reservation.publish ();
  }
  if (operation == slide_page_operation::paste_before ||
      operation == slide_page_operation::paste_after) {
    const QMimeData* offer= QApplication::clipboard ()->mimeData ();
    if (!offer || !offer->hasFormat (slide_clipboard_mime)) return false;
    const QByteArray bytes= offer->data (slide_clipboard_mime);
    auto reservation= actor_blob_registry::instance ().allocate (
      std::size_t (bytes.size ()));
    if (!bytes.isEmpty ())
      std::memcpy (reservation.data (), bytes.constData (),
                   std::size_t (bytes.size ()));
    payload= reservation.publish ();
  }
  auto sent= buffer_actor::try_submit_to (
    actor, actor_command_kind::edit_slide_page, view,
    payload, ATHENA_NO_BLOB, EXECUTION_CAPABILITY_BUFFER,
    static_cast<std::uint64_t> (operation),
    static_cast<std::uint64_t> (static_cast<std::int64_t> (index)), confirmed);
  if (!sent && payload != ATHENA_NO_BLOB)
    (void) actor_blob_registry::instance ().discard (payload);
  return static_cast<bool> (sent);
}

void
thumbnails_slide_set_clipboard (const std::string& xml) {
  auto* offer= new QMimeData;
  offer->setData (slide_clipboard_mime,
                  QByteArray (xml.data (), qsizetype (xml.size ())));
  QApplication::clipboard ()->setMimeData (offer);
}

void
thumbnails_slide_confirm_delete (athena_actor_id actor, athena_view_id view,
                                  int index, std::uint64_t stamp) {
  QTMMainTabWindow* shell= QTMMainTabWindow::topTabWindow ();
  QMessageBox prompt (QMessageBox::Warning, QObject::tr ("Delete slide"),
    QObject::tr ("Delete slide %1 and its contents?").arg (index + 1),
    QMessageBox::NoButton, shell);
  auto* erase= prompt.addButton (QObject::tr ("Delete"),
                                 QMessageBox::DestructiveRole);
  prompt.addButton (QMessageBox::Cancel);
  prompt.exec ();
  if (prompt.clickedButton () == erase)
    (void) thumbnails_slide_action (
      actor, view, slide_page_operation::erase, index, stamp);
}
