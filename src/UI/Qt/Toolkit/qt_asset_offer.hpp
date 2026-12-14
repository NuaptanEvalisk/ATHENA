// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once

#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include <QFileInfo>
#include <QMimeData>
#include <QMimeDatabase>
#include <QUrl>

inline bool
qt_picture_file (const QString& path) {
  return QMimeDatabase ().mimeTypeForFile (path, QMimeDatabase::MatchExtension)
    .name ().startsWith ("image/");
}

inline bool
qt_asset_url (const QUrl& u, tree& item) {
  if (qt_picture_file (u.path ())) return false;
  if (u.isLocalFile ()) {
    if (QFileInfo (u.toLocalFile ()).isDir ()) return false;
    item= tuple ("asset-file", from_qstring (u.toLocalFile ()));
  }
  else {
    if (u.scheme () != "https" && u.scheme () != "http") return false;
    // A normal web link is not an offer to import an attachment.
    auto type= QMimeDatabase ().mimeTypeForFile (u.path (), QMimeDatabase::MatchExtension);
    if (type.isDefault () || type.inherits ("text/html")) return false;
    item= tuple ("asset-url", from_qstring (u.toString (QUrl::FullyEncoded)),
                 from_qstring (QFileInfo (u.path ()).suffix ()));
  }
  return true;
}

inline bool
qt_asset_bytes (const QMimeData& mime, tree& item) {
  QMimeDatabase types;
  // Qt rich-text selections offer ODT alongside HTML and plain text.
  // A standalone document payload is still an attachment.
  const bool has_text= mime.hasText () || mime.hasHtml ();
  for (const QString& format: mime.formats ()) {
    // Clipboard protocols and alternate text/HTML representations are not files.
    auto type= types.mimeTypeForName (format);
    if (!format.contains ('/') || format.startsWith ("image/") ||
        format.startsWith ("chromium/") || format.startsWith ("x-special/") ||
        format.startsWith ("text/x-moz-") ||
        format == "text/plain" || format.startsWith ("text/plain;") ||
        format == "text/html" || format == "text/uri-list" ||
        format.startsWith ("application/x-qt") || format.startsWith ("application/x-kde") ||
        format.startsWith ("application/x-athena") || format.startsWith ("application/x-texmacs") ||
        format.contains ("portal.") || format.startsWith ("application/x-moz-") ||
        format == "application/x-color" ||
        (has_text && (format == "application/vnd.oasis.opendocument.text" ||
                      format == "text/rtf" || format == "application/rtf" ||
                      format == "application/xhtml+xml")) ||
        (format == "application/octet-stream" && mime.hasImage ()))
      continue;
    auto bytes= mime.data (format);
    QString ext= type.preferredSuffix ();
    if (ext.isEmpty () || type.isDefault ())
      ext= types.mimeTypeForData (bytes).preferredSuffix ();
    item= tuple ("asset-bytes", string (bytes.constData (), bytes.size ()),
                 from_qstring (ext.isEmpty () ? QStringLiteral ("bin") : ext));
    return true;
  }
  return false;
}

inline bool
qt_clipboard_assets (const QMimeData& mime, tree& content) {
  if (!mime.hasUrls ()) return qt_asset_bytes (mime, content);
  tree items (CONCAT);
  bool has_asset= false;
  for (const auto& u: mime.urls ()) {
    tree item;
    if (qt_asset_url (u, item)) has_asset= true;
    else if (u.isLocalFile () && qt_picture_file (u.path ()))
      item= tree (IMAGE, from_qstring (u.toLocalFile ()), "", "", "", "");
    else item= compound ("hlink", from_qstring (u.fileName ()), from_qstring (u.toString ()));
    if (N(items)) items << " ";
    items << item;
  }
  if (has_asset) content= N(items) == 1 ? items[0] : items;
  if (has_asset) return true;
  return qt_asset_bytes (mime, content);
}
