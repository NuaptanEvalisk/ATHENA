// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#include "UI/Qt/Document/QTMFileShare.hpp"
#include "UI/Qt/Shell/QTMApplication.hpp"

#include <QApplication>
#include <QDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QPointer>
#include <QTemporaryDir>
#include <QUrl>
#include <QVBoxLayout>

namespace {
class ShareFiles final: public QListWidget {
  QMimeData* mimeData (const QList<QListWidgetItem*>& items) const override {
    auto* mime= new QMimeData;
    mime->setUrls ({items.first ()->data (Qt::UserRole).toUrl ()});
    return mime;
  }
  Qt::DropActions supportedDropActions () const override { return Qt::CopyAction; }
public:
  explicit ShareFiles (QWidget* parent): QListWidget (parent) {
    setDragDropMode (QAbstractItemView::DragOnly);
    setDefaultDropAction (Qt::CopyAction);
    setIconSize (QSize (52, 52));
    setWordWrap (true);
  }
};

class ShareDialog final: public QDialog {
  QLabel* status_;
  ShareFiles* files_;
public:
  ShareDialog (QWidget* parent, const QString& name): QDialog (parent) {
    setAttribute (Qt::WA_DeleteOnClose);
    setWindowTitle (tr ("Share by Drag and Drop"));
    auto* layout= new QVBoxLayout (this);
    status_= new QLabel (tr ("Preparing %1...").arg (name), this);
    status_->setTextFormat (Qt::PlainText);
    status_->setWordWrap (true);
    layout->addWidget (status_);
    files_= new ShareFiles (this);
    layout->addWidget (files_);
    resize (420, 150);
    show ();
  }
  void finish (const QString& path, QString error) {
    QFileInfo info (path);
    if (error.isEmpty () && (!info.isFile () || !info.isReadable () || !info.size ()))
      error= tr ("No readable output file was produced.");
    if (!error.isEmpty ()) {
      status_->setText (error);
      files_->hide ();
      return;
    }
    auto icon= tmapp ()->icon_manager ().getDocumentIcon (info.fileName ());
    if (icon.isNull ()) icon= QFileIconProvider ().icon (info);
    auto* item= new QListWidgetItem (icon, info.fileName (), files_);
    item->setData (Qt::UserRole, QUrl::fromLocalFile (info.absoluteFilePath ()));
    item->setToolTip (tr ("Drag %1 to another application").arg (info.fileName ()));
    files_->setCurrentItem (item);
    status_->hide ();
  }
};
}

void qtm_share_existing_file (QWidget* parent, const QString& path) {
  (new ShareDialog (parent, QFileInfo (path).fileName ()))->finish (path, {});
}

void qtm_share_export (QWidget* parent, const QString& filename, QTMShareExport write) {
  QPointer<ShareDialog> dialog= new ShareDialog (parent, filename);
  // Receivers may open a URL after the dialog closes. Keep each snapshot
  // distinct and available for the lifetime of this application session.
  static QTemporaryDir session;
  QTemporaryDir snapshot (session.filePath ("share-XXXXXX"));
  if (!session.isValid () || !snapshot.isValid ()) {
    dialog->finish ({}, QObject::tr ("Cannot create temporary share directory: %1")
      .arg (session.isValid () ? snapshot.errorString () : session.errorString ()));
    return;
  }
  snapshot.setAutoRemove (false);
  const QString path= snapshot.filePath (filename);
  write (path, [dialog, path] (QString error) {
    QMetaObject::invokeMethod (qApp, [dialog, path, error] {
      if (dialog) dialog->finish (path, error);
    }, Qt::QueuedConnection);
  });
}
