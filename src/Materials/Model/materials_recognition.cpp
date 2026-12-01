/******************************************************************************
* MODULE     : materials_recognition.cpp
* DESCRIPTION: Local extraction and provider-assisted Material recognition
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Materials/Model/materials_recognition.hpp"
#include "athena_platform.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeDatabase>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#if !ATHENA_PLATFORM_IPADOS
#include <QProcess>
#endif
#include <QRegularExpression>
#include <QTimer>
#include <QThread>
#include <QTemporaryDir>
#include <QUrl>
#include <QUrlQuery>
#include <QXmlStreamReader>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <set>

namespace fs= std::filesystem;

namespace {

QString
qs (const std::string& value) {
  return QString::fromUtf8 (value.data (), (qsizetype) value.size ());
}

std::string
ss (const QString& value) {
  QByteArray bytes= value.toUtf8 ();
  return std::string (bytes.constData (), (size_t) bytes.size ());
}

QString
qpath (const fs::path& path) {
  return QString::fromUtf8 (path.u8string ().c_str ());
}

bool
compact_east_asian_person_name (QString value) {
  value.remove (QRegularExpression (QStringLiteral ("[^\\p{L}]")));
  static const QRegularExpression name (
    QStringLiteral (
      "^(?:(?:\\p{sc=Han}|\\p{sc=Hiragana}|\\p{sc=Katakana}){2,6}|"
      "\\p{sc=Hangul}{2,4})$"),
    QRegularExpression::UseUnicodePropertiesOption);
  return name.match (value).hasMatch ();
}

QString
normalize_east_asian_name_spacing (QString value) {
  if (!compact_east_asian_person_name (value)) return value.trimmed ();
  value.remove (QRegularExpression (QStringLiteral ("[^\\p{L}]")));
  return value;
}

struct NormalizedCreatorCredit {
  std::string role;
  std::string literal;
};

NormalizedCreatorCredit
normalize_creator_credit (const std::string& role,
                          const std::string& literal) {
  QString value= qs (literal).trimmed ();
  static const QRegularExpression credit (
    QStringLiteral (
      "^((?:\\p{sc=Han}|\\p{sc=Hiragana}|\\p{sc=Katakana}|"
      "\\p{sc=Hangul}){2,6}?)\\s*"
      "(编著|編著|撰著|主编|主編|编纂|編纂|编译|編譯|翻译|翻譯|"
      "校注|著|撰|编|編|译|譯|注)[.。]?$"),
    QRegularExpression::UseUnicodePropertiesOption);
  QRegularExpressionMatch match= credit.match (value);
  if (!match.hasMatch () ||
      !compact_east_asian_person_name (match.captured (1)))
    return {role, ss (normalize_east_asian_name_spacing (value))};
  QString marker= match.captured (2);
  std::string normalized_role= role;
  if (marker == "主编" || marker == "主編" || marker == "编" ||
      marker == "編" || marker == "编纂" || marker == "編纂" ||
      marker == "校注" || marker == "注")
    normalized_role= "editor";
  else if (marker == "译" || marker == "譯" || marker == "翻译" ||
           marker == "翻譯" || marker == "编译" || marker == "編譯")
    normalized_role= "translator";
  return {normalized_role, ss (match.captured (1))};
}

struct EmbeddedCreatorCandidate {
  QString value;
  std::string source;
  double confidence= 0.0;
};

struct LayoutLine {
  QString text;
  double x= 0.0;
  double y= 0.0;
  double width= 0.0;
  double height= 0.0;
};

struct LayoutPage {
  double width= 0.0;
  double height= 0.0;
  double recognition_confidence= 100.0;
  std::vector<LayoutLine> lines;
};

std::string
json_text (const QJsonValue& value) {
  if (value.isString ()) return ss (value.toString ().trimmed ());
  if (value.isDouble ()) return ss (QString::number (value.toDouble (), 'g', 15));
  return {};
}

void
set_field (MaterialRecord& material, const std::string& name,
           const std::string& value, const std::string& source,
           double confidence, bool replace= false) {
  if (value.empty ()) return;
  auto existing= std::find_if (
    material.fields.begin (), material.fields.end (),
    [&] (const MaterialField& field) { return field.name == name; });
  if (existing == material.fields.end ())
    material.fields.push_back ({name, value, "", 0});
  else if (replace)
    existing->value= value;
  else return;
  material.provenance.push_back (
    {name, source, "", value, confidence});
}

double
field_confidence (const MaterialRecord& material, const std::string& name) {
  double result= 0.0;
  for (const MaterialProvenance& provenance: material.provenance)
    if (provenance.field_name == name)
      result= std::max (result, provenance.confidence);
  return result;
}

double
creator_confidence (const MaterialRecord& material) {
  return field_confidence (material, "creator");
}

bool
set_field_if_stronger (MaterialRecord& material, const std::string& name,
                       const std::string& value, const std::string& source,
                       double confidence) {
  if (value.empty ()) return false;
  bool missing= material.field (name).empty ();
  if (!missing && confidence <= field_confidence (material, name)) return false;
  set_field (material, name, value, source, confidence, !missing);
  return true;
}

void
add_creator (MaterialRecord& material, const std::string& role,
             const std::string& given, const std::string& family,
             const std::string& literal, const std::string& source= {},
             double confidence= 1.0) {
  if (given.empty () && family.empty () && literal.empty ()) return;
  NormalizedCreatorCredit credit= normalize_creator_credit (role, literal);
  for (const MaterialCreator& creator: material.creators)
    if (creator.role == credit.role && creator.given == given &&
        creator.family == family && creator.literal == credit.literal) return;
  material.creators.push_back (
    {credit.role, given, family, credit.literal, "",
     (int) material.creators.size ()});
  if (!source.empty ()) {
    std::string observed= literal;
    if (observed.empty ()) {
      observed= given;
      if (!observed.empty () && !family.empty ()) observed += " ";
      observed += family;
    }
    material.provenance.push_back (
      {"creator", source, "", observed, confidence});
  }
}

void
add_literal_creators (MaterialRecord& material, const QString& raw,
                      const std::string& role= "author",
                      const std::string& source= {},
                      double confidence= 1.0) {
  QString value= raw.trimmed ();
  if (value.isEmpty ()) return;
  const QStringList names= value.split (
    QRegularExpression (QStringLiteral ("\\s*(?:;|\\band\\b)\\s*"),
                        QRegularExpression::CaseInsensitiveOption),
    Qt::SkipEmptyParts);
  for (const QString& name: names)
    add_creator (material, role, "", "", ss (name), source, confidence);
}

bool
run_process (const std::string& executable, const QStringList& arguments,
             int timeout_ms, QByteArray& output, std::string& diagnostic,
             const std::function<bool ()>& cancelled,
             bool graceful_shutdown= false) {
#if ATHENA_PLATFORM_IPADOS
  (void) arguments;
  (void) timeout_ms;
  (void) cancelled;
  (void) graceful_shutdown;
  output.clear ();
  diagnostic= executable.empty ()
    ? "External material helper is unavailable on iPadOS"
    : executable + " is unavailable on iPadOS";
  return false;
#else
  if (executable.empty ()) return false;
  QProcess process;
  process.setProgram (qs (executable));
  process.setArguments (arguments);
  process.setProcessChannelMode (QProcess::SeparateChannels);
  process.start ();
  if (!process.waitForStarted (3000)) {
    diagnostic= "Could not start " + executable + ": " +
                ss (process.errorString ());
    return false;
  }
  QElapsedTimer elapsed;
  elapsed.start ();
  const int limit= std::max (1000, timeout_ms);
  while (process.state () != QProcess::NotRunning) {
    process.waitForFinished (100);
    QCoreApplication::processEvents (QEventLoop::AllEvents, 25);
    if (cancelled && cancelled ()) {
      if (graceful_shutdown) {
        process.terminate ();
        process.waitForFinished (5000);
      }
      process.kill ();
      process.waitForFinished (1000);
      diagnostic= "Material recognition cancelled";
      return false;
    }
    if (process.state () == QProcess::NotRunning) break;
    if (elapsed.elapsed () >= limit) {
      if (graceful_shutdown) {
        process.terminate ();
        process.waitForFinished (5000);
      }
      process.kill ();
      process.waitForFinished (1000);
      diagnostic= executable + " timed out";
      return false;
    }
  }
  output= process.readAllStandardOutput ();
  QByteArray stderr_data= process.readAllStandardError ();
  if (process.exitStatus () != QProcess::NormalExit || process.exitCode () != 0) {
    diagnostic= executable + " failed";
    if (!stderr_data.trimmed ().isEmpty ())
      diagnostic += ": " + ss (QString::fromUtf8 (stderr_data).trimmed ());
    return false;
  }
  if (!stderr_data.trimmed ().isEmpty ())
    diagnostic= executable + ": " +
                ss (QString::fromUtf8 (stderr_data).trimmed ());
  return true;
#endif
}

QString
json_value_string (const QJsonValue& value) {
  if (value.isString ()) return value.toString ().trimmed ();
  if (value.isArray ()) {
    QStringList parts;
    for (const QJsonValue& part: value.toArray ()) {
      QString text= json_value_string (part);
      if (!text.isEmpty ()) parts << text;
    }
    return parts.join ("; ");
  }
  if (value.isObject ()) {
    QJsonObject object= value.toObject ();
    for (const QString& preferred:
         {QStringLiteral ("x-default"), QStringLiteral ("en")}) {
      QString text= json_value_string (object.value (preferred));
      if (!text.isEmpty ()) return text;
    }
    for (auto it= object.constBegin (); it != object.constEnd (); ++it) {
      QString text= json_value_string (it.value ());
      if (!text.isEmpty ()) return text;
    }
  }
  return {};
}

QString
first_json_string (const QJsonObject& object,
                   std::initializer_list<const char*> names) {
  for (const char* name: names) {
    QString text= json_value_string (
      object.value (QString::fromLatin1 (name)));
    if (!text.isEmpty ()) return text;
  }
  return {};
}

bool has_title_substance (const QString& text);

void
apply_exiftool_metadata (
  const QJsonObject& object, MaterialRecord& material,
  std::vector<EmbeddedCreatorCandidate>& creator_candidates,
  QStringList& software_values, std::vector<std::string>& diagnostics) {
  QString embedded_title= first_json_string (
    object, {"XMP-dc:Title", "PDF:Title", "Title",
             "File:DocumentName", "DocumentName"});
  double embedded_title_confidence= 0.86;
  static const QRegularExpression placeholder_title (
    QStringLiteral (
      "^(?:untitled|document|djvu document|ssreader print|[0-9]+|"
      ".+\\.(?:pdf|dvi|ps|docx?))$"),
    QRegularExpression::CaseInsensitiveOption |
      QRegularExpression::UseUnicodePropertiesOption);
  if (!has_title_substance (embedded_title)) embedded_title_confidence= 0.0;
  else if (placeholder_title.match (embedded_title.trimmed ()).hasMatch ())
    embedded_title_confidence= 0.25;
  if (embedded_title_confidence > 0.0)
    set_field (material, "title", ss (embedded_title), "embedded-metadata",
               embedded_title_confidence);
  set_field (material, "date",
             ss (first_json_string (
               object, {"XMP-prism:PublicationDate", "XMP-dc:Date",
                        "Date", "PublicationDate", "PublishedDate"})),
             "embedded-metadata", 0.60);
  set_field (material, "publisher",
             ss (first_json_string (
               object, {"XMP-dc:Publisher", "Publisher"})),
             "embedded-metadata", 0.65);
  set_field (material, "language",
             ss (first_json_string (
               object, {"XMP-dc:Language", "Language"})),
             "embedded-metadata", 0.65);
  auto candidate= [&] (std::initializer_list<const char*> names,
                        const std::string& source, double confidence) {
    QString value= first_json_string (object, names);
    if (!value.isEmpty ())
      creator_candidates.push_back ({value, source, confidence});
  };
  candidate ({"XMP-dc:Creator"}, "xmp-dc", 0.78);
  candidate ({"PDF:Author"}, "pdf-author", 0.66);
  candidate ({"Author"}, "embedded-author", 0.62);
  for (std::initializer_list<const char*> names:
       {std::initializer_list<const char*> {"PDF:Creator", "Creator"},
        std::initializer_list<const char*> {"XMP-xmp:CreatorTool", "CreatorTool"},
        std::initializer_list<const char*> {"PDF:Producer", "XMP-pdf:Producer",
                                             "Producer"}}) {
    QString value= first_json_string (object, names);
    if (!value.isEmpty ()) software_values << value;
  }
  if (material.field ("title").empty ())
    diagnostics.push_back ("Embedded metadata did not contain a title");
}

int
first_json_integer (const QJsonObject& object,
                    std::initializer_list<const char*> names) {
  for (const char* name: names) {
    QJsonValue value= object.value (QString::fromLatin1 (name));
    if (value.isDouble ()) return value.toInt ();
    if (value.isString ()) {
      bool ok= false;
      int result= value.toString ().toInt (&ok);
      if (ok) return result;
    }
  }
  return 0;
}

QString
normalize_printed_text (QString text) {
  text.replace (QStringLiteral ("ﬀ "), QStringLiteral ("ff"));
  text.replace (QStringLiteral ("ﬁ "), QStringLiteral ("fi"));
  text.replace (QStringLiteral ("ﬂ "), QStringLiteral ("fl"));
  text.replace (QChar (0xfb00), QStringLiteral ("ff"));
  text.replace (QChar (0xfb01), QStringLiteral ("fi"));
  text.replace (QChar (0xfb02), QStringLiteral ("fl"));
  text.replace (QChar (0xfb03), QStringLiteral ("ffi"));
  text.replace (QChar (0xfb04), QStringLiteral ("ffl"));
  return text.simplified ();
}

QString
normalize_ocr_text (QString text) {
  text= normalize_printed_text (text);
  static const QRegularExpression between_han (
    QStringLiteral ("(?<=\\p{sc=Han})\\s+(?=\\p{sc=Han})"),
    QRegularExpression::UseUnicodePropertiesOption);
  text.remove (between_han);
  return text;
}

void
merge_visual_lines (LayoutPage& page, double baseline_tolerance) {
  if (page.lines.size () < 2) return;
  std::vector<LayoutLine> merged;
  for (const LayoutLine& incoming: page.lines) {
    if (!merged.empty ()) {
      LayoutLine& previous= merged.back ();
      double gap= incoming.x - previous.x - previous.width;
      double tolerance= std::max (previous.height, incoming.height) *
                        baseline_tolerance;
      double maximum_gap= page.width > 0.0 ? page.width * 0.08
                                           : tolerance * 8.0;
      if (std::abs (incoming.y - previous.y) <= tolerance &&
          gap >= -1.0 && gap <= maximum_gap) {
        previous.text= normalize_printed_text (
          previous.text + ' ' + incoming.text);
        double right= std::max (previous.x + previous.width,
                                incoming.x + incoming.width);
        double bottom= std::max (previous.y + previous.height,
                                 incoming.y + incoming.height);
        previous.x= std::min (previous.x, incoming.x);
        previous.y= std::min (previous.y, incoming.y);
        previous.width= right - previous.x;
        previous.height= bottom - previous.y;
        continue;
      }
    }
    merged.push_back (incoming);
  }
  page.lines= std::move (merged);
}

std::vector<LayoutPage>
parse_bbox_layout (const QByteArray& document, std::string& diagnostic) {
  std::vector<LayoutPage> pages;
  QByteArray sanitized;
  sanitized.reserve (document.size ());
  for (char byte: document) {
    unsigned char value= (unsigned char) byte;
    if (value >= 0x20 || byte == '\t' || byte == '\n' || byte == '\r')
      sanitized.append (byte);
  }
  QXmlStreamReader xml (sanitized);
  LayoutLine line;
  bool in_line= false;
  while (!xml.atEnd ()) {
    xml.readNext ();
    if (xml.isStartElement () && xml.name () == u"page") {
      LayoutPage page;
      page.width= xml.attributes ().value (u"width").toDouble ();
      page.height= xml.attributes ().value (u"height").toDouble ();
      pages.push_back (page);
    }
    else if (xml.isStartElement () && xml.name () == u"line" &&
             !pages.empty ()) {
      double x_min= xml.attributes ().value (u"xMin").toDouble ();
      double y_min= xml.attributes ().value (u"yMin").toDouble ();
      double x_max= xml.attributes ().value (u"xMax").toDouble ();
      double y_max= xml.attributes ().value (u"yMax").toDouble ();
      line= LayoutLine {};
      line.x= x_min;
      line.y= y_min;
      line.width= std::max (0.0, x_max - x_min);
      line.height= std::max (0.0, y_max - y_min);
      in_line= true;
    }
    else if (xml.isStartElement () && xml.name () == u"word" && in_line) {
      QString word= xml.readElementText ().trimmed ();
      if (!word.isEmpty ()) {
        if (!line.text.isEmpty ()) line.text += ' ';
        line.text += word;
      }
    }
    else if (xml.isEndElement () && xml.name () == u"line" && in_line) {
      line.text= normalize_printed_text (line.text);
      if (!line.text.isEmpty ()) pages.back ().lines.push_back (line);
      in_line= false;
    }
  }
  if (xml.hasError ()) {
    diagnostic= "Could not parse PDF page layout: " + ss (xml.errorString ());
    return {};
  }
  for (LayoutPage& page: pages)
    std::sort (page.lines.begin (), page.lines.end (),
               [] (const LayoutLine& left, const LayoutLine& right) {
      if (std::abs (left.y - right.y) > 1.0) return left.y < right.y;
      return left.x < right.x;
    });
  for (LayoutPage& page: pages) merge_visual_lines (page, 0.35);
  return pages;
}

bool
has_letters (const QString& text) {
  return std::any_of (text.begin (), text.end (),
                      [] (QChar character) { return character.isLetter (); });
}

bool
has_title_substance (const QString& text) {
  int letters= 0;
  for (QChar character: text)
    if (character.isLetter () && ++letters >= 2) return true;
  return false;
}

bool
contains_digit (const QString& text) {
  return std::any_of (text.begin (), text.end (),
                      [] (QChar character) { return character.isDigit (); });
}

bool
book_boilerplate (const QString& text) {
  static const QRegularExpression boilerplate (
    QStringLiteral (
      "^(?:isbn|e-isbn|doi|copyright|©|library of congress|"
      "mathematics subject classification|printed on|editorial board|"
      "editors?-in-chief|for other titles|www\\.|springer(?:$|\\s)|"
      "universitext$|graduate texts in mathematics|lecture notes in mathematics|"
      "preface|contents|acknowledg(?:e)?ments?)"),
    QRegularExpression::CaseInsensitiveOption |
      QRegularExpression::UseUnicodePropertiesOption);
  return boilerplate.match (text.trimmed ()).hasMatch ();
}

bool
title_page_auxiliary_line (const QString& text) {
  static const QRegularExpression auxiliary (
    QStringLiteral (
      "(?:https?://|www\\.|@|^(?:version|edition|revised|corrections?)\\b|"
      "^(?:published|copyright|all rights reserved)\\b)"),
    QRegularExpression::CaseInsensitiveOption |
      QRegularExpression::UseUnicodePropertiesOption);
  return auxiliary.match (text.trimmed ()).hasMatch ();
}

bool
title_page_institution_line (const QString& text) {
  static const QRegularExpression institution (
    QStringLiteral (
      "\\b(?:university|college|department|school|institute|laboratory|"
      "faculty|press|publisher)\\b|(?:大学|学院|系|研究所|实验室|出版社)"),
    QRegularExpression::CaseInsensitiveOption |
      QRegularExpression::UseUnicodePropertiesOption);
  return institution.match (text.trimmed ()).hasMatch ();
}

bool
probable_person_line (const QString& text) {
  QString value= normalize_printed_text (text);
  if (value.size () < 3 || value.size () > 100 || contains_digit (value) ||
      book_boilerplate (value)) return false;
  NormalizedCreatorCredit credit= normalize_creator_credit (
    "author", ss (value));
  if (credit.literal != ss (value))
    return compact_east_asian_person_name (qs (credit.literal));
  QStringList words= value.split (' ', Qt::SkipEmptyParts);
  if (words.size () == 1) return false;
  if (words.size () > 10) return false;
  int name_words= 0;
  for (QString word: words) {
    word.remove (QRegularExpression (QStringLiteral ("^[^\\p{L}]+|[^\\p{L}.']+$")));
    if (word.isEmpty ()) continue;
    QString lower= word.toLower ();
    if (lower == "de" || lower == "del" || lower == "van" ||
        lower == "von" || lower == "da" || lower == "di" ||
        lower == "jr" || lower == "jr.") continue;
    if (word.size () == 1) return false;
    if (!word.front ().isUpper ()) return false;
    name_words++;
  }
  return name_words >= 2;
}

bool
plain_east_asian_person_line (const QString& text) {
  QString compact= text;
  compact.remove (QRegularExpression (QStringLiteral ("[^\\p{L}]")));
  static const QRegularExpression plain_name (
    QStringLiteral (
      "^(?:(?:\\p{sc=Han}){2,4}|(?:\\p{sc=Hiragana}|"
      "\\p{sc=Katakana}){2,6}|\\p{sc=Hangul}{2,4})$"),
    QRegularExpression::UseUnicodePropertiesOption);
  return plain_name.match (compact).hasMatch () &&
         !title_page_institution_line (text) &&
         !title_page_auxiliary_line (text);
}

bool
plain_east_asian_author_position (const LayoutPage& page,
                                  const LayoutLine& title,
                                  const LayoutLine& candidate,
                                  double maximum) {
  if (!plain_east_asian_person_line (candidate.text) ||
      candidate.height > maximum * 0.82)
    return false;
  if (page.width <= 0.0) return true;
  double center= candidate.x + candidate.width * 0.5;
  bool centered= std::abs (center - page.width * 0.5) <= page.width * 0.20;
  bool title_aligned= std::abs (candidate.x - title.x) <= maximum * 1.5;
  return candidate.width <= page.width * 0.35 &&
         (centered || title_aligned);
}

bool
probable_date_line (const QString& text) {
  static const QRegularExpression date (
    QStringLiteral (
      "^(?:(?:january|february|march|april|may|june|july|august|"
      "september|october|november|december)\\s+)?"
      "(?:\\d{1,2}(?:st|nd|rd|th)?[,]?\\s+)?(?:18|19|20)\\d{2}$"),
    QRegularExpression::CaseInsensitiveOption);
  return date.match (text.trimmed ()).hasMatch ();
}

bool
strong_person_name_signal (const QString& text) {
  if (!probable_person_line (text)) return false;
  QStringList words= normalize_printed_text (text).split (
    ' ', Qt::SkipEmptyParts);
  if (words.size () == 2 || text.contains ('.') || text.contains (','))
    return true;
  static const QRegularExpression suffix (
    QStringLiteral ("\\b(?:jr|sr|ii|iii|iv)\\.?$"),
    QRegularExpression::CaseInsensitiveOption);
  return suffix.match (text.trimmed ()).hasMatch ();
}

struct BookTitleCandidate {
  QString title;
  QStringList authors;
  double recognition_confidence= 100.0;
  double score= -std::numeric_limits<double>::infinity ();
};

QString evidence_form (const QString& text);

BookTitleCandidate
book_title_candidate (const LayoutPage& page, int page_index) {
  BookTitleCandidate result;
  result.recognition_confidence= page.recognition_confidence;
  if (page.lines.empty ()) return result;
  double maximum= 0.0;
  for (const LayoutLine& line: page.lines)
    if (has_letters (line.text) && !book_boilerplate (line.text) &&
        line.text.size () >= 4 && line.text.size () <= 100 &&
        !(contains_digit (line.text) && line.text.size () < 8))
      maximum= std::max (maximum, line.height);
  const double minimum_title_height=
    page.height > 0.0 ? std::max (4.0, page.height * 0.008) : 4.0;
  if (maximum < minimum_title_height) return result;

  int anchor= -1;
  for (int i=1; i<(int) page.lines.size (); ++i) {
    const QString raw= page.lines[(size_t) i].text;
    NormalizedCreatorCredit credit= normalize_creator_credit (
      "author", ss (raw));
    if (credit.literal == ss (raw) ||
        !compact_east_asian_person_name (qs (credit.literal)))
      continue;
    const LayoutLine& preceding= page.lines[(size_t) i - 1];
    if (has_letters (preceding.text) &&
        !book_boilerplate (preceding.text) &&
        preceding.text.size () >= 4 && preceding.text.size () <= 100 &&
        page.lines[(size_t) i].y - preceding.y <= maximum * 4.0) {
      anchor= i - 1;
      maximum= preceding.height;
      break;
    }
  }
  if (anchor < 0)
    for (int i=0; i<(int) page.lines.size (); ++i) {
      const LayoutLine& line= page.lines[(size_t) i];
      if (line.height >= maximum * 0.88 && has_letters (line.text) &&
          !book_boilerplate (line.text) &&
          !(contains_digit (line.text) && line.text.size () < 8)) {
        anchor= i;
        break;
      }
    }
  if (anchor < 0) return result;

  const double title_top= page.lines[(size_t) anchor].y;
  const double page_limit= page.height > 0.0 ? page.height * 0.72
                                             : title_top + maximum * 16.0;
  const double title_limit= std::min (page_limit,
                                      title_top + maximum * 16.0);
  int authors_after_start= -1;
  int authors_after_end= -1;
  for (int i=anchor + 1; i<(int) page.lines.size () &&
       page.lines[(size_t) i].y <= title_limit; ++i) {
    const QString raw= page.lines[(size_t) i].text;
    NormalizedCreatorCredit credit= normalize_creator_credit (
      "author", ss (raw));
    if (credit.literal != ss (raw) &&
        compact_east_asian_person_name (qs (credit.literal))) {
      authors_after_start= i;
      authors_after_end= i + 1;
      while (authors_after_end<(int) page.lines.size () &&
             page.lines[(size_t) authors_after_end].y <= title_limit) {
        const QString next= page.lines[(size_t) authors_after_end].text;
        NormalizedCreatorCredit next_credit= normalize_creator_credit (
          "author", ss (next));
        if (next_credit.literal == ss (next) ||
            !compact_east_asian_person_name (qs (next_credit.literal)))
          break;
        ++authors_after_end;
      }
      break;
    }
  }
  if (authors_after_start < 0)
    for (int i=anchor + 1; i<(int) page.lines.size () &&
         page.lines[(size_t) i].y <= title_limit; ++i) {
      const LayoutLine& line= page.lines[(size_t) i];
      const LayoutLine& preceding= page.lines[(size_t) i - 1];
      const double gap= line.y - preceding.y - preceding.height;
      bool latin_name= probable_person_line (line.text);
      bool east_asian_name= page_index <= 1 &&
        plain_east_asian_author_position (
          page, page.lines[(size_t) anchor], line, maximum);
      bool spatially_separate= line.height <= maximum * 0.78 ||
                               gap >= maximum;
      if (title_page_institution_line (line.text) ||
          title_page_auxiliary_line (line.text) ||
          (!latin_name && !east_asian_name) || !spatially_separate)
        continue;
      authors_after_start= i;
      authors_after_end= i + 1;
      while (authors_after_end<(int) page.lines.size () &&
             page.lines[(size_t) authors_after_end].y <= title_limit) {
        const LayoutLine& author= page.lines[(size_t) authors_after_end];
        const LayoutLine& previous=
          page.lines[(size_t) authors_after_end - 1];
        if (author.y - previous.y - previous.height > maximum * 1.5 ||
            title_page_institution_line (author.text) ||
            title_page_auxiliary_line (author.text) ||
            !probable_person_line (author.text))
          break;
        ++authors_after_end;
      }
      break;
    }
  if (authors_after_start < 0)
    for (int date_index=anchor + 1;
         date_index<(int) page.lines.size () &&
         page.lines[(size_t) date_index].y <= title_limit;
         ++date_index) {
      if (!probable_date_line (page.lines[(size_t) date_index].text)) continue;
      int start= date_index;
      while (start > anchor + 1 &&
             probable_person_line (page.lines[(size_t) start - 1].text) &&
             page.lines[(size_t) start - 1].height <= maximum * 0.85)
        --start;
      if (start == date_index) continue;
      bool strong= date_index - start >= 2;
      for (int i=start; i<date_index; ++i)
        strong|= strong_person_name_signal (page.lines[(size_t) i].text);
      if (strong) {
        authors_after_start= start;
        authors_after_end= date_index;
        break;
      }
    }
  QStringList title_lines;
  const LayoutLine* previous_title= nullptr;
  for (int i=anchor; i<(int) page.lines.size (); ++i) {
    const LayoutLine& line= page.lines[(size_t) i];
    if (line.y > title_limit) break;
    if (i == authors_after_start) break;
    if (book_boilerplate (line.text) ||
        title_page_auxiliary_line (line.text) ||
        title_page_institution_line (line.text)) {
      if (!title_lines.isEmpty ()) break;
      continue;
    }
    if (probable_date_line (line.text)) break;
    if (line.height < maximum * 0.42 || !has_letters (line.text)) {
      if (!title_lines.isEmpty ()) break;
      continue;
    }
    if (previous_title != nullptr &&
        line.y - previous_title->y - previous_title->height > maximum * 1.8)
      break;
    if (contains_digit (line.text) && line.text.size () < 20) continue;
    title_lines << line.text;
    previous_title= &line;
  }
  if (title_lines.isEmpty ()) return result;
  result.title= normalize_printed_text (title_lines.join (' '));
  if (!has_title_substance (result.title) || result.title.size () > 300 ||
      book_boilerplate (result.title)) {
    result.title.clear ();
    return result;
  }

  for (int i=0; page_index <= 2 && i<anchor; ++i) {
    const LayoutLine& line= page.lines[(size_t) i];
    if (line.y >= title_top || line.height < maximum * 0.23 ||
        title_page_institution_line (line.text) ||
        title_page_auxiliary_line (line.text))
      continue;
    if (strong_person_name_signal (line.text)) result.authors << line.text;
  }
  if (authors_after_start >= 0)
    for (int i=authors_after_start; i<authors_after_end; ++i)
      result.authors << page.lines[(size_t) i].text;
  double relative_size= page.height > 0.0 ? maximum / page.height * 1000.0
                                          : maximum;
  result.score= relative_size * 2.0 + result.authors.size () * 35.0 -
                std::min<size_t> (page.lines.size (), 100) * 0.15 -
                page_index * 18.0;
  if (result.authors.isEmpty ()) result.score -= 45.0;
  return result;
}

double
apply_book_title_pages (const std::vector<LayoutPage>& pages,
                        const std::string& source, double confidence,
                        bool require_author,
                        MaterialRecord& material,
                        std::vector<std::string>& diagnostics) {
  BookTitleCandidate best;
  for (int index=0; index<(int) pages.size (); ++index) {
    BookTitleCandidate candidate= book_title_candidate (
      pages[(size_t) index], index);
    if (candidate.title.isEmpty () ||
        (require_author && candidate.authors.isEmpty ())) continue;
    if (source == "title-page-ocr" &&
        candidate.recognition_confidence < 45.0) continue;
    if (candidate.score > best.score) best= std::move (candidate);
  }
  if (best.title.isEmpty ()) return 0.0;
  double effective_confidence= confidence;
  if (source == "title-page-ocr")
    effective_confidence= std::min (
      confidence, 0.45 + best.recognition_confidence / 200.0);
  if (best.authors.isEmpty ())
    effective_confidence= std::min (effective_confidence, 0.70);
  const QString existing_title= qs (material.field ("title"));
  const bool title_agrees= existing_title.isEmpty () ||
    evidence_form (existing_title) == evidence_form (best.title);
  bool title_changed= set_field_if_stronger (
    material, "title", ss (best.title), source, effective_confidence);
  bool replace_creators= !best.authors.isEmpty () &&
    (title_changed || title_agrees) &&
    (material.creators.empty () ||
     effective_confidence > creator_confidence (material));
  bool changed= title_changed;
  if (replace_creators) {
    material.creators.clear ();
    for (const QString& author: best.authors)
      add_creator (material, "author", "", "", ss (author), source,
                   effective_confidence);
    changed= true;
  }
  if (!changed) return 0.0;
  material.item_type= "book";
  diagnostics.push_back (
    "Recognized book metadata from " + source);
  return effective_confidence;
}

QString
evidence_form (const QString& text) {
  QString normalized= text.normalized (QString::NormalizationForm_KC).toCaseFolded ();
  normalized.remove (QRegularExpression (QStringLiteral ("[^\\p{L}\\p{N}]+")));
  return normalized;
}

void
apply_embedded_creator_candidates (
  const std::vector<EmbeddedCreatorCandidate>& candidates,
  const QStringList& software_values, const QString& evidence,
  MaterialRecord& material, std::vector<std::string>& diagnostics) {
  if (!material.creators.empty ()) return;
  const QString normalized_evidence= evidence_form (evidence);
  std::set<QString> software;
  for (const QString& value: software_values) software.insert (evidence_form (value));
  for (const EmbeddedCreatorCandidate& candidate: candidates) {
    QStringList names= candidate.value.split (
      QRegularExpression (QStringLiteral ("\\s*(?:;|\\band\\b)\\s*"),
                          QRegularExpression::CaseInsensitiveOption),
      Qt::SkipEmptyParts);
    for (const QString& raw_name: names) {
      QString name= normalize_printed_text (raw_name);
      QString normalized= evidence_form (name);
      bool is_software= software.count (normalized) != 0;
      bool malformed= normalized.size () < 3 || contains_digit (name) ||
                      name.contains ('/') || name.contains ('\\');
      bool corroborated= !normalized.isEmpty () &&
                         normalized_evidence.contains (normalized);
      if (!is_software && !malformed && corroborated)
        add_creator (material, "author", "", "", ss (name),
                     candidate.source, candidate.confidence);
      else diagnostics.push_back (
        "Ignored uncorroborated embedded author candidate: " + ss (name));
    }
  }
}

std::vector<LayoutPage>
parse_tesseract_tsv (const QByteArray& output) {
  struct LineAccumulator {
    int left= std::numeric_limits<int>::max ();
    int top= std::numeric_limits<int>::max ();
    int right= 0;
    int bottom= 0;
    double confidence_sum= 0.0;
    int confidence_count= 0;
    QStringList words;
  };
  std::map<QString, LineAccumulator> accumulated;
  int page_width= 0;
  int page_height= 0;
  const QList<QByteArray> rows= output.split ('\n');
  for (int row=1; row<rows.size (); ++row) {
    QList<QByteArray> columns= rows[row].split ('\t');
    if (columns.size () < 11) continue;
    if (columns[0] == "1") {
      page_width= columns[8].toInt ();
      page_height= columns[9].toInt ();
      continue;
    }
    if (columns.size () < 12 || columns[0] != "5") continue;
    QString word= QString::fromUtf8 (columns[11]).trimmed ();
    if (word.isEmpty ()) continue;
    bool ok= false;
    int left= columns[6].toInt (&ok);
    if (!ok) continue;
    int top= columns[7].toInt ();
    int width= columns[8].toInt ();
    int height= columns[9].toInt ();
    double confidence= columns[10].toDouble ();
    QString key= QString::fromLatin1 (columns[2]) + ':' +
                 QString::fromLatin1 (columns[3]) + ':' +
                 QString::fromLatin1 (columns[4]);
    LineAccumulator& line= accumulated[key];
    line.left= std::min (line.left, left);
    line.top= std::min (line.top, top);
    line.right= std::max (line.right, left + width);
    line.bottom= std::max (line.bottom, top + height);
    if (confidence >= 0.0) {
      line.confidence_sum += confidence;
      line.confidence_count++;
    }
    line.words << word;
  }
  LayoutPage page;
  page.width= page_width;
  page.height= page_height;
  double confidence_sum= 0.0;
  int confidence_count= 0;
  for (const auto& [key, value]: accumulated) {
    (void) key;
    LayoutLine line;
    line.text= normalize_ocr_text (value.words.join (' '));
    line.x= value.left;
    line.y= value.top;
    line.width= std::max (0, value.right - value.left);
    line.height= std::max (0, value.bottom - value.top);
    if (!line.text.isEmpty ()) page.lines.push_back (line);
    confidence_sum += value.confidence_sum;
    confidence_count += value.confidence_count;
  }
  if (confidence_count > 0)
    page.recognition_confidence= confidence_sum / confidence_count;
  std::sort (page.lines.begin (), page.lines.end (),
             [] (const LayoutLine& left, const LayoutLine& right) {
    if (std::abs (left.y - right.y) > 3.0) return left.y < right.y;
    return left.x < right.x;
             });
  merge_visual_lines (page, 0.35);
  return page.lines.empty () ? std::vector<LayoutPage> {}
                             : std::vector<LayoutPage> {page};
}

int
layout_letter_count (const std::vector<LayoutPage>& pages) {
  int result= 0;
  for (const LayoutPage& page: pages)
    for (const LayoutLine& line: page.lines)
      for (QChar character: line.text)
        if (character.isLetter ()) result++;
  return result;
}

bool
layout_text_is_usable (const std::vector<LayoutPage>& pages) {
  int lines= 0;
  int short_lines= 0;
  for (const LayoutPage& page: pages)
    for (const LayoutLine& line: page.lines) {
      int letters= 0;
      for (QChar character: line.text)
        if (character.isLetter ()) letters++;
      if (letters == 0) continue;
      lines++;
      if (letters <= 2) short_lines++;
    }
  if (layout_letter_count (pages) < 80) return false;
  return lines < 20 || short_lines * 10 < lines * 7;
}

QStringList
ocr_language_candidates (const MaterialRecognitionOptions& options,
                         const QString& text_hint) {
  QString configured= qs (options.ocr_languages).trimmed ();
  if (!configured.isEmpty () && configured != "auto") return {configured};
  static const QRegularExpression han (
    QStringLiteral ("\\p{sc=Han}"),
    QRegularExpression::UseUnicodePropertiesOption);
  return han.match (text_hint).hasMatch ()
           ? QStringList ({"chi_sim+eng", "eng"})
           : QStringList ({"eng", "chi_sim+eng"});
}

double
ocr_layout_score (const LayoutPage& page) {
  int letters= 0;
  int han_letters= 0;
  int suspicious= 0;
  static const QRegularExpression han (
    QStringLiteral ("\\p{sc=Han}"),
    QRegularExpression::UseUnicodePropertiesOption);
  for (const LayoutLine& line: page.lines)
    for (QChar character: line.text) {
      if (character == QChar::ReplacementCharacter) suspicious++;
      if (!character.isLetter ()) continue;
      letters++;
      if (han.match (QString (character)).hasMatch ()) han_letters++;
    }
  return page.recognition_confidence + std::min (10, letters / 20) +
         std::min (6, han_letters / 3) - suspicious * 8.0;
}

std::vector<LayoutPage>
ocr_pdf_front_matter (const fs::path& source,
                      const MaterialRecognitionOptions& options,
                      int page_count, const QString& text_hint,
                      std::vector<std::string>& diagnostics) {
  std::vector<LayoutPage> pages;
  QTemporaryDir temporary;
  if (!temporary.isValid ()) {
    diagnostics.push_back ("Could not create a temporary OCR directory");
    return pages;
  }
  int available_pages= page_count > 0 ? page_count : options.pdf_pages;
  int count= std::min ({std::max (1, available_pages),
                        std::max (1, options.pdf_pages), 5});
  QStringList language_candidates= ocr_language_candidates (
    options, text_hint);
  for (int page=1; page<=count; ++page) {
    if (options.cancelled && options.cancelled ()) break;
    if (options.progress)
      options.progress ("OCR title-page candidate " + std::to_string (page) +
                        " of " + std::to_string (count));
    QString prefix= temporary.path () + "/page";
    QByteArray ignored;
    std::string render_diagnostic;
    bool rendered= run_process (
      options.pdf_page_renderer,
      {"-f", QString::number (page), "-l", QString::number (page),
       "-singlefile", "-r", "200", "-png", qpath (source), prefix},
      options.providers.timeout_ms, ignored, render_diagnostic,
      options.cancelled);
    QString image= prefix + ".png";
    if (!rendered || !QFileInfo::exists (image)) {
      if (!render_diagnostic.empty ())
        diagnostics.push_back (render_diagnostic);
      break;
    }
    LayoutPage best_page;
    double best_score= -std::numeric_limits<double>::infinity ();
    std::string ocr_diagnostic;
    for (const QString& languages: language_candidates) {
      QByteArray tsv;
      std::string attempt_diagnostic;
      bool recognized= run_process (
        options.ocr_engine,
        {image, "stdout", "-l", languages, "--psm", "3", "tsv"},
        options.providers.timeout_ms, tsv, attempt_diagnostic,
        options.cancelled);
      if (!recognized) {
        if (attempt_diagnostic == "Material recognition cancelled") {
          ocr_diagnostic= attempt_diagnostic;
          break;
        }
        if (!attempt_diagnostic.empty ()) ocr_diagnostic= attempt_diagnostic;
        continue;
      }
      std::vector<LayoutPage> recognized_pages= parse_tesseract_tsv (tsv);
      if (recognized_pages.empty ()) continue;
      double score= ocr_layout_score (recognized_pages.front ());
      if (score > best_score) {
        best_score= score;
        best_page= std::move (recognized_pages.front ());
      }
    }
    if (best_page.lines.empty ()) {
      if (!ocr_diagnostic.empty ()) diagnostics.push_back (ocr_diagnostic);
      break;
    }
    pages.push_back (std::move (best_page));
  }
  return pages;
}

bool
valid_isbn (QString value) {
  value.remove (QRegularExpression ("[^0-9Xx]"));
  if (value.size () == 10) {
    int sum= 0;
    for (int i=0; i<10; ++i) {
      int digit= (i == 9 && value[i].toUpper () == 'X')
        ? 10 : value[i].digitValue ();
      if (digit < 0) return false;
      sum += (10 - i) * digit;
    }
    return sum % 11 == 0;
  }
  if (value.size () == 13) {
    int sum= 0;
    for (int i=0; i<13; ++i) {
      int digit= value[i].digitValue ();
      if (digit < 0) return false;
      sum += digit * ((i % 2) ? 3 : 1);
    }
    return sum % 10 == 0;
  }
  return false;
}

void
append_identifier (std::vector<MaterialIdentifier>& identifiers,
                   const std::string& scheme, const std::string& value) {
  std::string normalized= MaterialsStore::normalize_identifier (scheme, value);
  if (normalized.empty ()) return;
  for (const MaterialIdentifier& existing: identifiers)
    if (existing.scheme == scheme && existing.normalized_value == normalized)
      return;
  identifiers.push_back ({scheme, value, normalized});
}

void
extract_identifiers (const QString& text,
                     std::vector<MaterialIdentifier>& identifiers) {
  QRegularExpression doi (
    QStringLiteral ("\\b10\\.[0-9]{4,9}/[-._;()/:A-Z0-9]+"),
    QRegularExpression::CaseInsensitiveOption);
  QRegularExpressionMatchIterator doi_matches= doi.globalMatch (text);
  while (doi_matches.hasNext ()) {
    QString value= doi_matches.next ().captured (0);
    while (!value.isEmpty () && QStringLiteral (".,;:)]}").contains (value.back ()))
      value.chop (1);
    append_identifier (identifiers, "doi", ss (value));
  }

  QRegularExpression isbn (
    QStringLiteral ("(?:ISBN(?:-1[03])?\\s*:?\\s*)?"
                    "((?:97[89][ -]?)?[0-9][0-9Xx -]{8,20}[0-9Xx])"),
    QRegularExpression::CaseInsensitiveOption);
  QRegularExpressionMatchIterator isbn_matches= isbn.globalMatch (text);
  while (isbn_matches.hasNext ()) {
    QString value= isbn_matches.next ().captured (1);
    if (valid_isbn (value)) append_identifier (identifiers, "isbn", ss (value));
  }

  QRegularExpression arxiv (
    QStringLiteral ("(?:arXiv\\s*:\\s*)?"
                    "((?:[a-z-]+(?:\\.[A-Z]{2})?/[0-9]{7}|"
                    "[0-9]{4}\\.[0-9]{4,5})(?:v[0-9]+)?)"),
    QRegularExpression::CaseInsensitiveOption);
  QRegularExpressionMatchIterator arxiv_matches= arxiv.globalMatch (text);
  while (arxiv_matches.hasNext ())
    append_identifier (identifiers, "arxiv",
                       ss (arxiv_matches.next ().captured (1)));

  QRegularExpression pmid (
    QStringLiteral ("\\bPMID\\s*:?\\s*([0-9]{4,12})\\b"),
    QRegularExpression::CaseInsensitiveOption);
  QRegularExpressionMatchIterator pmid_matches= pmid.globalMatch (text);
  while (pmid_matches.hasNext ())
    append_identifier (identifiers, "pmid",
                       ss (pmid_matches.next ().captured (1)));
}

int
first_printed_page_number (const QString& page_text) {
  QRegularExpression standalone_number (
    QStringLiteral ("(?m)^[ \\t]*([0-9]{1,6})[ \\t]*$"));
  QRegularExpressionMatch match= standalone_number.match (page_text);
  return match.hasMatch () ? match.captured (1).toInt () : -1;
}

QString
collapse_spaced_letters (const QString& text) {
  QStringList words= text.simplified ().split (' ', Qt::SkipEmptyParts);
  QStringList result;
  for (int i=0; i<words.size ();) {
    int end= i;
    while (end<words.size () && words[end].size () == 1 &&
           words[end][0].isLetter ())
      ++end;
    if (end - i >= 2) {
      QString word;
      for (int j=i; j<end; ++j) word += words[j];
      result << word;
      i= end;
    }
    else result << words[i++];
  }
  return result.join (' ');
}

QString
name_case (const QString& text) {
  QString result= text.simplified ().toLower ();
  bool capitalize= true;
  for (QChar& character: result) {
    if (character.isLetter ()) {
      if (capitalize) character= character.toUpper ();
      capitalize= false;
    }
    else capitalize= character.isSpace () || character == '-' ||
                     character == '\'';
  }
  return result;
}

bool
probable_author_line (const QString& text) {
  QString value= text.simplified ();
  QStringList words= value.split (' ', Qt::SkipEmptyParts);
  if (words.size () < 2 || words.size () > 12) return false;
  bool has_letter= false;
  for (QChar character: value) {
    if (character.isDigit ()) return false;
    if (!character.isLetter ()) continue;
    has_letter= true;
    if (character.isLower ()) return false;
  }
  return has_letter;
}

bool
apply_journal_structure (const QString& first_page, MaterialRecord& material,
                         std::vector<std::string>& diagnostics) {
  QStringList lines= first_page.split ('\n');
  QRegularExpression masthead (
    QStringLiteral ("^(.+?)\\s+([0-9]+)(?:\\.([0-9]+))?\\.\\s+"
                    "(.+?)\\s+((?:18|19|20)[0-9]{2})\\s*,\\s*"
                    "([0-9]+)\\s*[-\\x{2013}\\x{2014}]\\s*([0-9]+)\\s*$"),
    QRegularExpression::UseUnicodePropertiesOption);
  QRegularExpression abstract_marker (
    QStringLiteral ("^a\\s*b\\s*s\\s*t\\s*r\\s*a\\s*c\\s*t\\s*[.:]"),
    QRegularExpression::CaseInsensitiveOption |
      QRegularExpression::UseUnicodePropertiesOption);
  int masthead_line= -1;
  int abstract_line= -1;
  QRegularExpressionMatch masthead_match;
  for (int i=0; i<lines.size (); ++i) {
    QString line= lines[i].simplified ();
    if (masthead_line < 0) {
      QRegularExpressionMatch match= masthead.match (line);
      if (match.hasMatch ()) {
        masthead_line= i;
        masthead_match= match;
      }
    }
    if (abstract_marker.match (line).hasMatch ()) {
      abstract_line= i;
      break;
    }
  }
  if (masthead_line < 0 || abstract_line < 0) return false;

  int title_start= -1;
  bool crossed_blank_line= false;
  for (int i= masthead_line + 1; i<abstract_line; ++i) {
    QString line= lines[i].trimmed ();
    if (line.isEmpty ()) {
      crossed_blank_line= true;
      continue;
    }
    if (crossed_blank_line) {
      title_start= i;
      break;
    }
  }
  if (title_start < 0) return false;

  QStringList title_and_author;
  for (int i= title_start; i<abstract_line; ++i) {
    QString line= collapse_spaced_letters (lines[i]);
    if (!line.isEmpty ()) title_and_author << line;
  }
  if (title_and_author.size () < 2 ||
      !probable_author_line (title_and_author.back ()))
    return false;
  QString author= name_case (title_and_author.takeLast ());
  QString title= title_and_author.join (' ').simplified ();
  if (title.isEmpty ()) return false;

  material.item_type= "journalArticle";
  set_field (material, "title", ss (title), "document-structure", 0.90, true);
  set_field (material, "publicationTitle", ss (masthead_match.captured (1)),
             "document-structure", 0.94, true);
  set_field (material, "volume", ss (masthead_match.captured (2)),
             "document-structure", 0.88, true);
  if (!masthead_match.captured (3).isEmpty ())
    set_field (material, "issue", ss (masthead_match.captured (3)),
               "document-structure", 0.86, true);
  set_field (material, "date", ss (masthead_match.captured (5)),
             "document-structure", 0.92, true);
  set_field (material, "pages",
             ss (masthead_match.captured (6) + "-" +
                 masthead_match.captured (7)),
             "document-structure", 0.96, true);
  if (material.creators.empty ())
    add_literal_creators (material, author, "author",
                          "document-structure", 0.90);
  diagnostics.push_back (
    "Recognized a journal article from its masthead and abstract heading");
  return true;
}

void
apply_pdf_structure (const QString& text, int physical_page_count,
                     MaterialRecord& material,
                     std::vector<std::string>& diagnostics) {
  QStringList physical_pages= text.split ('\f');
  while (!physical_pages.isEmpty () &&
         physical_pages.front ().trimmed ().isEmpty ())
    physical_pages.removeFirst ();
  while (!physical_pages.isEmpty () &&
         physical_pages.back ().trimmed ().isEmpty ())
    physical_pages.removeLast ();
  if (physical_pages.isEmpty ()) return;
  if (apply_journal_structure (physical_pages.front (), material,
                               diagnostics))
    return;
  QStringList lines= physical_pages.front ().split ('\n');
  int heading_line= -1;
  QString chapter_title;
  QRegularExpression chapter_heading (
    QStringLiteral ("^chapter\\s+([0-9]+|[ivxlcdm]+)"
                    "(?:\\s*[:.\\-]\\s*(.+))?$"),
    QRegularExpression::CaseInsensitiveOption);
  for (int i=0; i<lines.size (); ++i) {
    QString line= lines[i].trimmed ();
    if (line.isEmpty ()) continue;
    QRegularExpressionMatch match= chapter_heading.match (line);
    if (!match.hasMatch ()) break;
    heading_line= i;
    chapter_title= match.captured (2).trimmed ();
    break;
  }
  if (heading_line < 0) return;
  if (chapter_title.isEmpty ())
    for (int i= heading_line + 1; i<lines.size (); ++i) {
      QString candidate= lines[i].simplified ();
      if (candidate.isEmpty ()) continue;
      chapter_title= candidate;
      break;
    }
  if (chapter_title.isEmpty () || chapter_title.size () > 300) return;

  std::string old_title= material.field ("title");
  if (!old_title.empty () && old_title != ss (chapter_title))
    set_field (material, "bookTitle", old_title, "embedded-metadata", 0.72,
               material.field ("bookTitle").empty ());
  material.item_type= "bookSection";
  set_field (material, "title", ss (chapter_title), "document-structure",
             0.94, true);

  int first_page= first_printed_page_number (physical_pages.front ());
  int last_page= first_printed_page_number (physical_pages.back ());
  if (first_page > 0 && last_page >= first_page &&
      (physical_page_count <= 0 ||
       last_page - first_page + 1 <= physical_page_count + 2)) {
    std::string pages= std::to_string (first_page);
    if (last_page != first_page)
      pages += "-" + std::to_string (last_page);
    set_field (material, "pages", pages, "document-structure", 0.96, true);
  }
  diagnostics.push_back (
    "Recognized a book section from its chapter heading and printed pages");
}

struct HttpResult {
  QByteArray body;
  int status= 0;
  std::string error;
};

HttpResult
http_get (const QUrl& url, const MaterialProviderOptions& options,
          const QByteArray& accept= "application/json") {
  QNetworkAccessManager manager;
  QNetworkRequest request (url);
  request.setRawHeader ("Accept", accept);
  QByteArray agent= "ATHENA-Materials/1.0";
  if (!options.contact_email.empty ())
    agent += " (mailto:" + QByteArray::fromStdString (options.contact_email) + ")";
  request.setRawHeader ("User-Agent", agent);
  QNetworkReply* reply= manager.get (request);
  QEventLoop loop;
  QTimer timer;
  QTimer cancellation_timer;
  bool was_cancelled= false;
  timer.setSingleShot (true);
  QObject::connect (&timer, &QTimer::timeout, &loop, [&] {
    reply->abort ();
    loop.quit ();
  });
  cancellation_timer.setInterval (100);
  QObject::connect (&cancellation_timer, &QTimer::timeout, &loop, [&] {
    if (options.cancelled && options.cancelled ()) {
      was_cancelled= true;
      reply->abort ();
      loop.quit ();
    }
  });
  QObject::connect (reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
  timer.start (std::max (1000, options.timeout_ms));
  cancellation_timer.start ();
  loop.exec ();
  cancellation_timer.stop ();
  timer.stop ();

  HttpResult result;
  result.status= reply->attribute (
    QNetworkRequest::HttpStatusCodeAttribute).toInt ();
  result.body= reply->readAll ();
  if (was_cancelled)
    result.error= "Material recognition cancelled";
  else if (reply->error () != QNetworkReply::NoError)
    result.error= ss (reply->errorString ());
  reply->deleteLater ();
  return result;
}

std::string
date_parts (const QJsonValue& value) {
  if (!value.isObject ()) return {};
  QJsonArray outer= value.toObject ().value ("date-parts").toArray ();
  if (outer.isEmpty () || !outer[0].isArray ()) return {};
  QStringList parts;
  for (const QJsonValue& part: outer[0].toArray ())
    if (part.isDouble ()) parts << QString::number (part.toInt ());
  return ss (parts.join ("-"));
}

std::string
crossref_type (const std::string& value) {
  if (value == "journal-article") return "journalArticle";
  if (value == "book-chapter" || value == "book-section") return "bookSection";
  if (value == "proceedings-article") return "conferencePaper";
  if (value == "dissertation") return "thesis";
  if (value == "report") return "report";
  if (value == "posted-content") return "preprint";
  if (value == "book" || value == "monograph" || value == "edited-book")
    return "book";
  return "document";
}

std::string
container_field (const std::string& item_type) {
  if (item_type == "bookSection" || item_type == "encyclopediaArticle" ||
      item_type == "dictionaryEntry")
    return "bookTitle";
  if (item_type == "conferencePaper") return "proceedingsTitle";
  return "publicationTitle";
}

bool
apply_crossref (const std::string& doi, const MaterialProviderOptions& options,
                MaterialRecord& material, std::string& error) {
  QUrl url (QStringLiteral ("https://api.crossref.org/works/") +
            QString::fromLatin1 (QUrl::toPercentEncoding (qs (doi))));
  HttpResult response= http_get (url, options);
  if (!response.error.empty ()) { error= response.error; return false; }
  QJsonDocument document= QJsonDocument::fromJson (response.body);
  if (!document.isObject ()) { error= "Crossref returned invalid JSON"; return false; }
  QJsonObject message= document.object ().value ("message").toObject ();
  if (message.isEmpty ()) { error= "Crossref did not return a work"; return false; }
  material.item_type= crossref_type (json_text (message.value ("type")));
  QJsonArray titles= message.value ("title").toArray ();
  if (material.item_type == "book")
    set_field (material, "subtitle", ss (json_value_string (message.value ("subtitle"))),
               "crossref", 0.98, true);
  QJsonArray containers= message.value ("container-title").toArray ();
  set_field (material, "title",
             titles.isEmpty () ? std::string () : json_text (titles.at (0)),
             "crossref", 0.98, true);
  set_field (material, container_field (material.item_type),
             containers.isEmpty () ? std::string ()
                                   : json_text (containers.at (0)),
             "crossref", 0.96, true);
  set_field (material, "date", date_parts (message.value ("issued")),
             "crossref", 0.96, true);
  for (const char* name: {"publisher", "volume", "issue", "page", "URL", "abstract"}) {
    std::string target= name;
    if (target == "page") target= "pages";
    if (target == "URL") target= "url";
    if (target == "abstract") {
      if (material.item_type == "book") continue;
      target= "abstractNote";
    }
    set_field (material, target, json_text (message.value (name)),
               "crossref", 0.94, true);
  }
  material.creators.clear ();
  for (const QJsonValue& value: message.value ("author").toArray ()) {
    QJsonObject author= value.toObject ();
    add_creator (material, "author", json_text (author.value ("given")),
                 json_text (author.value ("family")),
                 json_text (author.value ("name")), "crossref", 0.98);
  }
  return !material.field ("title").empty ();
}

bool
apply_openalex (const std::string& doi, const MaterialProviderOptions& options,
                MaterialRecord& material, std::string& error) {
  QUrl url (QStringLiteral ("https://api.openalex.org/works/https://doi.org/") +
            qs (doi));
  QUrlQuery query;
  if (!options.contact_email.empty ()) query.addQueryItem ("mailto", qs (options.contact_email));
  url.setQuery (query);
  HttpResult response= http_get (url, options);
  if (!response.error.empty ()) { error= response.error; return false; }
  QJsonDocument document= QJsonDocument::fromJson (response.body);
  if (!document.isObject ()) { error= "OpenAlex returned invalid JSON"; return false; }
  QJsonObject work= document.object ();
  set_field (material, "title", json_text (work.value ("title")),
             "openalex", 0.94, material.field ("title").empty ());
  set_field (material, "date", json_text (work.value ("publication_date")),
             "openalex", 0.92, material.field ("date").empty ());
  QJsonObject location= work.value ("primary_location").toObject ();
  QJsonObject source= location.value ("source").toObject ();
  std::string container_name= container_field (material.item_type);
  set_field (material, container_name, json_text (source.value ("display_name")),
             "openalex", 0.90, material.field (container_name).empty ());
  if (material.creators.empty ())
    for (const QJsonValue& value: work.value ("authorships").toArray ()) {
      QJsonObject author= value.toObject ().value ("author").toObject ();
      add_creator (material, "author", "", "",
                   json_text (author.value ("display_name")),
                   "openalex", 0.94);
    }
  return !material.field ("title").empty ();
}

bool
apply_open_library (const std::string& isbn,
                    const MaterialProviderOptions& options,
                    MaterialRecord& material, std::string& error) {
  QUrl url (qs (options.open_library_endpoint));
  QUrlQuery query;
  QString key= "ISBN:" + qs (isbn);
  query.addQueryItem ("bibkeys", key);
  query.addQueryItem ("jscmd", "data");
  query.addQueryItem ("format", "json");
  url.setQuery (query);
  HttpResult response= http_get (url, options);
  if (!response.error.empty ()) { error= response.error; return false; }
  QJsonParseError parse_error;
  QJsonDocument document= QJsonDocument::fromJson (response.body, &parse_error);
  if (parse_error.error != QJsonParseError::NoError || !document.isObject ()) {
    error= "Open Library returned invalid JSON";
    return false;
  }
  QJsonObject entry= document.object ().value (key).toObject ();
  if (entry.isEmpty ()) {
    error= "Open Library did not return a volume";
    return false;
  }
  bool book_section= material.item_type == "bookSection";
  if (!book_section) material.item_type= "book";
  set_field (material, book_section ? "bookTitle" : "title",
             json_text (entry.value ("title")), "open-library", 0.97, true);
  if (!book_section)
    set_field (material, "subtitle", json_text (entry.value ("subtitle")),
               "open-library", 0.97, true);
  set_field (material, "date", json_text (entry.value ("publish_date")),
             "open-library", 0.94, true);
  if (!book_section)
    set_field (material, "numPages", json_text (entry.value ("pagination")),
               "open-library", 0.90, true);
  set_field (material, "url", json_text (entry.value ("url")),
             "open-library", 0.90, material.field ("url").empty ());
  QJsonArray publishers= entry.value ("publishers").toArray ();
  if (!publishers.isEmpty ())
    set_field (material, "publisher",
               json_text (publishers[0].toObject ().value ("name")),
               "open-library", 0.94, true);
  material.creators.clear ();
  for (const QJsonValue& author: entry.value ("authors").toArray ())
    add_creator (material, "author", "", "",
                 json_text (author.toObject ().value ("name")),
                 "open-library", 0.97);
  return !material.field ("title").empty ();
}

bool
apply_google_books (const std::string& isbn,
                    const MaterialProviderOptions& options,
                    MaterialRecord& material, std::string& error) {
  QUrl url ("https://www.googleapis.com/books/v1/volumes");
  QUrlQuery query;
  query.addQueryItem ("q", "isbn:" + qs (isbn));
  query.addQueryItem ("maxResults", "1");
  url.setQuery (query);
  HttpResult response= http_get (url, options);
  if (!response.error.empty ()) { error= response.error; return false; }
  QJsonDocument document= QJsonDocument::fromJson (response.body);
  QJsonArray items= document.object ().value ("items").toArray ();
  if (items.isEmpty ()) { error= "Google Books did not return a volume"; return false; }
  QJsonObject info= items[0].toObject ().value ("volumeInfo").toObject ();
  bool book_section= material.item_type == "bookSection";
  if (!book_section) material.item_type= "book";
  set_field (material, book_section ? "bookTitle" : "title",
             json_text (info.value ("title")), "google-books", 0.94, true);
  set_field (material, "date", json_text (info.value ("publishedDate")),
             "google-books", 0.92, true);
  set_field (material, "publisher", json_text (info.value ("publisher")),
             "google-books", 0.92, true);
  if (!book_section)
    set_field (material, "subtitle", json_text (info.value ("subtitle")),
               "google-books", 0.94, true);
  else
    set_field (material, "abstractNote", json_text (info.value ("description")),
               "google-books", 0.85);
  set_field (material, "language", json_text (info.value ("language")),
             "google-books", 0.85, true);
  material.creators.clear ();
  for (const QJsonValue& author: info.value ("authors").toArray ())
    add_creator (material, "author", "", "", json_text (author),
                 "google-books", 0.94);
  return !material.field ("title").empty ();
}

bool
apply_arxiv (const std::string& id, const MaterialProviderOptions& options,
             MaterialRecord& material, std::string& error) {
  QUrl url ("https://export.arxiv.org/api/query");
  QUrlQuery query;
  query.addQueryItem ("id_list", qs (id));
  url.setQuery (query);
  HttpResult response= http_get (url, options, "application/atom+xml");
  if (!response.error.empty ()) { error= response.error; return false; }
  QXmlStreamReader xml (response.body);
  bool in_entry= false;
  QString title, summary, published;
  QStringList authors;
  while (!xml.atEnd ()) {
    xml.readNext ();
    if (xml.isStartElement ()) {
      QStringView name= xml.name ();
      if (name == u"entry") in_entry= true;
      else if (in_entry && name == u"title") title= xml.readElementText ();
      else if (in_entry && name == u"summary") summary= xml.readElementText ();
      else if (in_entry && name == u"published") published= xml.readElementText ();
      else if (in_entry && name == u"name") authors << xml.readElementText ();
    }
    else if (xml.isEndElement () && xml.name () == u"entry") break;
  }
  if (xml.hasError () || title.trimmed ().isEmpty ()) {
    error= xml.hasError () ? ss (xml.errorString ()) : "arXiv did not return a work";
    return false;
  }
  material.item_type= "preprint";
  set_field (material, "title", ss (title.simplified ()), "arxiv", 0.98, true);
  set_field (material, "abstractNote", ss (summary.simplified ()),
             "arxiv", 0.96, true);
  set_field (material, "date", ss (published.left (10)), "arxiv", 0.96, true);
  material.creators.clear ();
  for (const QString& author: authors)
    add_creator (material, "author", "", "", ss (author.trimmed ()),
                 "arxiv", 0.98);
  return true;
}

bool
apply_pubmed (const std::string& pmid, const MaterialProviderOptions& options,
              MaterialRecord& material, std::string& error) {
  QUrl url ("https://eutils.ncbi.nlm.nih.gov/entrez/eutils/esummary.fcgi");
  QUrlQuery query;
  query.addQueryItem ("db", "pubmed");
  query.addQueryItem ("id", qs (pmid));
  query.addQueryItem ("retmode", "json");
  if (!options.contact_email.empty ()) query.addQueryItem ("email", qs (options.contact_email));
  url.setQuery (query);
  HttpResult response= http_get (url, options);
  if (!response.error.empty ()) { error= response.error; return false; }
  QJsonObject root= QJsonDocument::fromJson (response.body).object ();
  QJsonObject entry= root.value ("result").toObject ().value (qs (pmid)).toObject ();
  if (entry.isEmpty ()) { error= "PubMed did not return a record"; return false; }
  material.item_type= "journalArticle";
  set_field (material, "title", json_text (entry.value ("title")),
             "pubmed", 0.98, true);
  set_field (material, "date", json_text (entry.value ("pubdate")),
             "pubmed", 0.95, true);
  set_field (material, "publicationTitle", json_text (entry.value ("fulljournalname")),
             "pubmed", 0.95, true);
  set_field (material, "volume", json_text (entry.value ("volume")),
             "pubmed", 0.93, true);
  set_field (material, "issue", json_text (entry.value ("issue")),
             "pubmed", 0.93, true);
  set_field (material, "pages", json_text (entry.value ("pages")),
             "pubmed", 0.93, true);
  material.creators.clear ();
  for (const QJsonValue& value: entry.value ("authors").toArray ())
    add_creator (material, "author", "", "",
                 json_text (value.toObject ().value ("name")),
                 "pubmed", 0.95);
  return !material.field ("title").empty ();
}

const MaterialIdentifier*
identifier (const std::vector<MaterialIdentifier>& identifiers,
            const std::string& scheme) {
  auto found= std::find_if (
    identifiers.begin (), identifiers.end (),
    [&] (const MaterialIdentifier& value) { return value.scheme == scheme; });
  return found == identifiers.end () ? nullptr : &*found;
}

void
query_providers (const MaterialProviderOptions& options,
                 MaterialRecognitionResult& result,
                 const std::function<void (const std::string&)>& progress) {
  const MaterialIdentifier* doi= identifier (result.identifiers, "doi");
  const MaterialIdentifier* isbn= identifier (result.identifiers, "isbn");
  const MaterialIdentifier* arxiv= identifier (result.identifiers, "arxiv");
  const MaterialIdentifier* pmid= identifier (result.identifiers, "pmid");
  std::string error;
  bool applied= false;
  if (options.cancelled && options.cancelled ()) return;
  if (doi && options.crossref) {
    if (progress)
      progress ("Waiting for Crossref metadata for DOI " +
                doi->normalized_value);
    applied= apply_crossref (doi->normalized_value, options, result.material,
                             error);
    if (!applied) result.diagnostics.push_back ("Crossref: " + error);
  }
  if (options.cancelled && options.cancelled ()) return;
  if (doi && options.openalex) {
    if (progress)
      progress ("Waiting for OpenAlex metadata for DOI " +
                doi->normalized_value);
    error.clear ();
    bool ok= apply_openalex (doi->normalized_value, options, result.material,
                             error);
    applied= applied || ok;
    if (!ok) result.diagnostics.push_back ("OpenAlex: " + error);
  }
  if (options.cancelled && options.cancelled ()) return;
  if (isbn && options.open_library) {
    if (progress)
      progress ("Waiting for Open Library metadata for ISBN " +
                isbn->normalized_value);
    error.clear ();
    bool ok= apply_open_library (isbn->normalized_value, options,
                                 result.material, error);
    applied= applied || ok;
    if (!ok) result.diagnostics.push_back ("Open Library: " + error);
  }
  if (options.cancelled && options.cancelled ()) return;
  if (isbn && options.google_books) {
    if (progress)
      progress ("Waiting for Google Books metadata for ISBN " +
                isbn->normalized_value);
    error.clear ();
    bool ok= apply_google_books (isbn->normalized_value, options,
                                 result.material, error);
    applied= applied || ok;
    if (!ok) result.diagnostics.push_back ("Google Books: " + error);
  }
  if (options.cancelled && options.cancelled ()) return;
  if (arxiv && options.arxiv) {
    if (progress)
      progress ("Waiting for arXiv metadata for " + arxiv->normalized_value);
    error.clear ();
    bool ok= apply_arxiv (arxiv->normalized_value, options, result.material,
                          error);
    applied= applied || ok;
    if (!ok) result.diagnostics.push_back ("arXiv: " + error);
  }
  if (options.cancelled && options.cancelled ()) return;
  if (pmid && options.pubmed) {
    if (progress)
      progress ("Waiting for PubMed metadata for PMID " +
                pmid->normalized_value);
    error.clear ();
    bool ok= apply_pubmed (pmid->normalized_value, options, result.material,
                           error);
    applied= applied || ok;
    if (!ok) result.diagnostics.push_back ("PubMed: " + error);
  }
  result.external_metadata_used= result.external_metadata_used || applied;
}

void
apply_hash_metadata (const QJsonObject& record,
                     MaterialRecognitionResult& result) {
  const std::string provider= json_text (record.value ("provider"));
  const std::string reference= json_text (record.value ("source"));
  const bool aggregate= record.value ("scope").toString () == "aggregate";
  const double confidence= aggregate ? 0.90 : 0.96;
  const QJsonObject fields= record.value ("fields").toObject ();
  for (const QJsonValue& warning: record.value ("warnings").toArray ())
    result.diagnostics.push_back (provider + ": " + json_text (warning));
  if (json_text (fields.value ("title")).empty ()) {
    result.diagnostics.push_back (provider + ": returned an empty title");
    return;
  }
  const std::string type= json_text (record.value ("item_type"));
  if (type == "book" || type == "journalArticle")
    result.material.item_type= type;
  result.metadata_source= provider;
  for (const char* field: {"title", "publisher", "date", "edition", "place",
                          "language", "series", "numPages", "pages",
                          "publicationTitle", "volume", "issue", "abstractNote", "subtitle"}) {
    if (type == "book" && std::string_view (field) == "abstractNote") continue;
    std::string value= json_text (fields.value (field));
    if (value.empty ()) continue;
    set_field (result.material, field, value, provider, confidence);
    result.material.provenance.back ().source_reference= reference;
  }
  double author_confidence= record.value ("creators_unparsed").toBool ()
    ? 0.80 : confidence;
  const QJsonArray creators= record.value ("creators").toArray ();
  for (const QJsonValue& entry: creators) {
    std::string name= json_text (entry);
    if (name.empty ()) continue;
    size_t before= result.material.provenance.size ();
    add_creator (result.material, "author", "", "", name, provider, author_confidence);
    if (result.material.provenance.size () > before)
      result.material.provenance.back ().source_reference= reference;
  }
  for (const QJsonValue& value: record.value ("identifiers").toArray ()) {
    QJsonObject entry= value.toObject ();
    std::string scheme= json_text (entry.value ("scheme"));
    std::string id= json_text (entry.value ("value"));
    if ((scheme != "doi" && scheme != "isbn") || id.empty ()) continue;
    result.material.provenance.push_back (
      {scheme, provider, reference, id, confidence});
    if (scheme == "isbn" && !valid_isbn (qs (id))) continue;
    append_identifier (result.identifiers, scheme, id);
  }
  result.external_metadata_used= true;
  result.diagnostics.push_back (provider + ": matched file MD5 " +
                                json_text (record.value ("md5")));
}

bool
apply_hash_response (const QByteArray& line, const QString& md5,
                     const QStringList& enabled, MaterialRecognitionResult& result,
                     std::string& error) {
  QJsonParseError parse_error;
  QJsonDocument document= QJsonDocument::fromJson (line, &parse_error);
  QJsonObject record= document.object ();
  if (parse_error.error != QJsonParseError::NoError || !document.isObject () ||
      record.value ("md5").toString () != md5) {
    result.diagnostics.push_back ("Metadata browser returned an invalid response: " +
      (parse_error.error != QJsonParseError::NoError
         ? ss (parse_error.errorString ()) : "expected an object with the requested MD5"));
    return true;
  }
  QString status= record.value ("status").toString ();
  if (status == "cancelled") {
    error= "Material recognition cancelled in the metadata browser";
    return false;
  }
  const QJsonArray records= record.value ("results").toArray ();
  if (records.isEmpty ()) {
    result.diagnostics.push_back ("Metadata browser returned no provider results");
    return true;
  }
  for (const QString& requested: enabled) {
    const QString provider= requested == "anna" ? "annas-archive" : requested;
    for (const QJsonValue& value: records) {
      QJsonObject entry= value.toObject ();
      if (entry.value ("provider").toString () != provider) continue;
      if (entry.value ("md5").toString () != md5) {
        result.diagnostics.push_back (ss (provider) + ": response MD5 mismatch");
        continue;
      }
      if (entry.value ("status").toString () == "found") {
        apply_hash_metadata (entry, result);
        if (result.external_metadata_used) return true;
      }
      else result.diagnostics.push_back (ss (provider) + ": " +
        json_text (entry.value ("status")) + " " + json_text (entry.value ("message")));
    }
  }
  return true;
}

bool
query_hash_metadata (const fs::path& source,
                     const MaterialRecognitionOptions& options,
                     MaterialRecognitionResult& result, std::string& error) {
  const auto& providers= options.providers;
  QStringList enabled;
  if (providers.libgen) enabled << "libgen";
  if (providers.zlibrary) enabled << "zlibrary";
  if (providers.annas_archive) enabled << "anna";
  if (enabled.isEmpty ()) return true;
  if (options.progress)
    options.progress ("Waiting for metadata browser lookup; complete any "
                      "verification in its browser window");
  // The independent helper owns one persistent profile. Serialize its use,
  // including when Materials recognition runs on multiple worker threads.
  static std::mutex browser_mutex;
  std::unique_lock<std::mutex> lock (browser_mutex, std::defer_lock);
  while (!lock.try_lock ()) {
    if (options.cancelled && options.cancelled ()) {
      error= "Material recognition cancelled";
      return false;
    }
    QThread::msleep (50);
    QCoreApplication::processEvents (QEventLoop::AllEvents, 25);
  }
  QFile file (qpath (source));
  if (!file.open (QIODevice::ReadOnly)) {
    error= ss (file.errorString ());
    return false;
  }
  QByteArray output;
  std::string diagnostic;
  QList<qint64> ends;
  if (file.peek (5) == "%PDF-") {
    bool parsed= run_process (providers.metadata_browser_helper,
      {"--revision-ends", file.fileName ()}, 30000, output, diagnostic, options.cancelled);
    if (options.cancelled && options.cancelled ()) {
      error= "Material recognition cancelled";
      return false;
    }
    const auto revisions= QJsonDocument::fromJson (output);
    if (parsed && revisions.isArray ()) {
      for (const auto& value: revisions.array ()) {
        qint64 end= value.toInteger ();
        if (end <= (ends.empty () ? 0 : ends.back ()) || end >= file.size ()) {
          ends.clear ();
          diagnostic= "invalid revision boundary";
          break;
        }
        ends.append (end);
      }
    } else if (parsed) diagnostic= "invalid revision list";
    if (!diagnostic.empty ())
      result.diagnostics.push_back ("PDF revision lookup: " + diagnostic);
  }
  ends.append (file.size ());
  QCryptographicHash hash (QCryptographicHash::Md5);
  QStringList hashes;
  for (qint64 end: ends) {
    while (file.pos () < end) {
      if (options.cancelled && options.cancelled ()) {
        error= "Material recognition cancelled";
        return false;
      }
      QByteArray bytes= file.read (std::min<qint64> (1024 * 1024, end - file.pos ()));
      if (bytes.isEmpty ()) {
        error= file.atEnd () ? "Material file truncated while hashing" : ss (file.errorString ());
        return false;
      }
      hash.addData (bytes);
    }
    hashes.append (QString::fromLatin1 (hash.result ().toHex ()));
  }
  QStringList arguments= {"--first-match", "--providers", enabled.join (','),
    "--anna-origin", qs (providers.annas_archive_origin),
    "--libgen-origin", qs (providers.libgen_origin),
    "--zlibrary-origin", qs (providers.zlibrary_origin)};
  arguments.append (hashes);
  bool ok= run_process (providers.metadata_browser_helper, arguments,
                       360000 * enabled.size (), output, diagnostic,
                       options.cancelled, true);
  if (!ok) {
    QJsonObject failure= QJsonDocument::fromJson (output.trimmed ()).object ();
    std::string message= json_text (failure.value ("message"));
    if (!message.empty ()) diagnostic += ": " + message;
    result.diagnostics.push_back ("Metadata browser: " + diagnostic);
    return true;
  }
  auto lines= output.trimmed ().split ('\n');
  for (qsizetype i= 0; i < lines.size () && i < hashes.size (); ++i) {
    if (!apply_hash_response (lines[i], hashes[i], enabled, result, error)) return false;
    if (result.external_metadata_used) return true;
  }
  return true;
}

bool
recognition_cancelled (const MaterialRecognitionOptions& options,
                       std::string& error) {
  if (!options.cancelled || !options.cancelled ()) return false;
  error= "Material recognition cancelled";
  return true;
}

void
report_progress (const MaterialRecognitionOptions& options,
                 const std::string& stage) {
  if (options.progress) options.progress (stage);
}

} // namespace

bool
athena_material_recognize_file (const fs::path& source,
                                const MaterialRecognitionOptions& options,
                                MaterialRecognitionResult& result,
                                std::string& error) {
  result= MaterialRecognitionResult {};
  if (!fs::exists (source) || !fs::is_regular_file (source)) {
    error= "Material source is not a regular file: " + source.string ();
    return false;
  }
  if (recognition_cancelled (options, error)) return false;
  if (!query_hash_metadata (source, options, result, error)) return false;
  if (recognition_cancelled (options, error)) return false;
  if (result.external_metadata_used) {
    result.material.identifiers= result.identifiers;
    result.material.review_state= "ready";
    result.confidence= 0.92;
    return true;
  }

  QByteArray metadata_output;
  std::string diagnostic;
  int pdf_page_count= 0;
  std::vector<EmbeddedCreatorCandidate> embedded_creators;
  QStringList metadata_software;
  std::vector<LayoutPage> front_layout;
  double title_page_confidence= 0.0;
  QString embedded_subject, embedded_description, embedded_title, embedded_subtitle;
  extract_identifiers (QFileInfo (qpath (source)).completeBaseName (),
                       result.identifiers);
  report_progress (options, "Reading embedded metadata with exiftool");
  if (run_process (options.metadata_extractor,
                   {"-json", "-G1", "-struct", "-charset", "filename=utf8",
                    qpath (source)}, options.providers.timeout_ms,
                   metadata_output, diagnostic, options.cancelled)) {
    QJsonDocument metadata= QJsonDocument::fromJson (metadata_output);
    if (metadata.isArray () && !metadata.array ().isEmpty () &&
        metadata.array ()[0].isObject ()) {
      QJsonObject object= metadata.array ()[0].toObject ();
      embedded_subject= first_json_string (object, {"PDF:Subject", "Subject"});
      embedded_description= first_json_string (object, {"XMP-dc:Description", "Description"});
      embedded_subtitle= first_json_string (object, {"Subtitle", "XMP-prism:Subtitle"});
      pdf_page_count= first_json_integer (
        object, {"PDF:PageCount", "File:PageCount", "PageCount"});
      apply_exiftool_metadata (
        object, result.material, embedded_creators, metadata_software,
        result.diagnostics);
      embedded_title= qs (result.material.field ("title"));
      extract_identifiers (
        QString::fromUtf8 (QJsonDocument (object).toJson (
          QJsonDocument::Compact)), result.identifiers);
      result.metadata_source= "exiftool";
    }
    else result.diagnostics.push_back ("exiftool returned invalid JSON");
  }
  else if (diagnostic == "Material recognition cancelled") {
    error= diagnostic;
    return false;
  }
  else if (!diagnostic.empty ()) result.diagnostics.push_back (diagnostic);

  if (recognition_cancelled (options, error)) return false;
  report_progress (options, "Detecting document type");
  QMimeDatabase mime_database;
  QString mime= mime_database.mimeTypeForFile (
    qpath (source), QMimeDatabase::MatchContent).name ();
  QByteArray text_bytes;
  diagnostic.clear ();
  QString suffix= QFileInfo (qpath (source)).suffix ();
  if (mime == "application/pdf" ||
      suffix.compare ("pdf", Qt::CaseInsensitive) == 0) {
    report_progress (
      options, "Extracting text from the first " +
               std::to_string (std::max (1, options.pdf_pages)) +
               " PDF pages with pdftotext");
    run_process (options.pdf_text_extractor,
                 {"-f", "1", "-l", QString::number (std::max (1, options.pdf_pages)),
                  "-enc", "UTF-8", qpath (source), "-"},
                 options.providers.timeout_ms, text_bytes, diagnostic,
                 options.cancelled);
    QByteArray layout_output;
    std::string layout_diagnostic;
    report_progress (options, "Reading title-page layout");
    if (run_process (
          options.pdf_text_extractor,
          {"-f", "1", "-l",
           QString::number (std::max (1, options.pdf_pages)),
           "-bbox-layout", "-enc", "UTF-8", qpath (source), "-"},
          options.providers.timeout_ms, layout_output, layout_diagnostic,
          options.cancelled)) {
      std::string parse_diagnostic;
      front_layout= parse_bbox_layout (layout_output, parse_diagnostic);
      if (!parse_diagnostic.empty ())
        result.diagnostics.push_back (parse_diagnostic);
    }
    else if (!layout_diagnostic.empty () &&
             layout_diagnostic != "Material recognition cancelled")
      result.diagnostics.push_back (layout_diagnostic);
    if (diagnostic.empty () &&
        pdf_page_count > std::max (1, options.pdf_pages)) {
      QByteArray final_page;
      std::string final_diagnostic;
      report_progress (options, "Extracting the final PDF page for page range");
      run_process (options.pdf_text_extractor,
                   {"-f", QString::number (pdf_page_count), "-l",
                    QString::number (pdf_page_count), "-enc", "UTF-8",
                    qpath (source), "-"},
                   options.providers.timeout_ms, final_page,
                   final_diagnostic, options.cancelled);
      if (final_diagnostic == "Material recognition cancelled") {
        error= final_diagnostic;
        return false;
      }
      if (!final_diagnostic.empty ())
        result.diagnostics.push_back (final_diagnostic);
      if (!final_page.trimmed ().isEmpty ()) {
        if (!text_bytes.endsWith ('\f')) text_bytes.append ('\f');
        text_bytes.append (final_page);
      }
    }
  }
  else if (mime.startsWith ("text/") || mime == "application/rtf") {
    report_progress (options, "Reading text content");
    QFile file (qpath (source));
    if (file.open (QIODevice::ReadOnly))
      text_bytes= file.read (std::max (1024, options.maximum_text_bytes));
  }
  if (diagnostic == "Material recognition cancelled") {
    error= diagnostic;
    return false;
  }
  if (!diagnostic.empty ()) result.diagnostics.push_back (diagnostic);
  if (text_bytes.size () > options.maximum_text_bytes)
    text_bytes.truncate (options.maximum_text_bytes);
  result.extracted_text= ss (QString::fromUtf8 (text_bytes));
  if (recognition_cancelled (options, error)) return false;
  if (mime == "application/pdf" ||
      suffix.compare ("pdf", Qt::CaseInsensitive) == 0) {
    QString creator_evidence= QFileInfo (qpath (source)).completeBaseName () +
                              '\n' + QString::fromUtf8 (text_bytes);
    apply_embedded_creator_candidates (
      embedded_creators, metadata_software, creator_evidence,
      result.material, result.diagnostics);
    bool complete_embedded_identity=
      !result.material.field ("title").empty () &&
      !result.material.creators.empty ();
    bool usable_front_layout= layout_text_is_usable (front_layout);
    apply_pdf_structure (QString::fromUtf8 (text_bytes), pdf_page_count,
                         result.material, result.diagnostics);
    if (result.material.item_type == "document" &&
        !complete_embedded_identity && usable_front_layout)
      title_page_confidence= apply_book_title_pages (
        front_layout, "title-page-layout", 0.92, false,
        result.material, result.diagnostics);
    if (!complete_embedded_identity && !usable_front_layout) {
      report_progress (options, "OCR is needed for scanned title pages");
      std::vector<LayoutPage> ocr_pages= ocr_pdf_front_matter (
        source, options, pdf_page_count, QString::fromUtf8 (text_bytes),
        result.diagnostics);
      title_page_confidence= std::max (
        title_page_confidence,
        apply_book_title_pages (
          ocr_pages, "title-page-ocr", 0.82, true,
          result.material, result.diagnostics));
    }
    if (complete_embedded_identity)
      result.diagnostics.push_back (
        "Kept corroborated embedded title and author metadata");
  }
  else {
    QString creator_evidence= QFileInfo (qpath (source)).completeBaseName () +
                              '\n' + QString::fromUtf8 (text_bytes);
    apply_embedded_creator_candidates (
      embedded_creators, metadata_software, creator_evidence,
      result.material, result.diagnostics);
  }
  report_progress (options,
                   "Recognizing DOI, ISBN, arXiv, and PMID identifiers");
  extract_identifiers (QString::fromUtf8 (text_bytes), result.identifiers);

  result.material.identifiers= result.identifiers;
  MaterialProviderOptions providers= options.providers;
  providers.cancelled= options.cancelled;
  query_providers (providers, result, options.progress);
  if (recognition_cancelled (options, error)) return false;
  result.material.identifiers= result.identifiers;

  report_progress (options, "Preparing recognized metadata for review");
  bool possible_book= result.material.item_type == "book" ||
    (result.material.item_type == "document" && identifier (result.identifiers, "isbn"));
  if (possible_book) {
    // PDF Subject often contains keywords. Only use it as a subtitle when
    // the front matter actually prints the title followed by that subject.
    if (embedded_subtitle.isEmpty () && !embedded_title.isEmpty () &&
        !embedded_subject.isEmpty ()) {
      QString pair= (embedded_title + " " + embedded_subject).simplified ();
      if (QString::fromUtf8 (text_bytes).section ('\f', 0, 4).simplified ()
            .contains (pair, Qt::CaseInsensitive))
        embedded_subtitle= embedded_subject;
    }
    if (!embedded_subtitle.isEmpty ()) result.material.item_type= "book";
  }
  if (result.material.item_type == "book")
    set_field (result.material, "subtitle", ss (embedded_subtitle),
               "embedded-metadata", 0.86);
  else
    set_field (result.material, "abstractNote",
               ss (embedded_description.isEmpty () ? embedded_subject : embedded_description),
               "embedded-metadata", 0.55);
  if (result.external_metadata_used) result.confidence= 0.96;
  else if (title_page_confidence > 0.0)
    result.confidence= title_page_confidence;
  else if (!result.material.field ("title").empty () &&
           !result.material.creators.empty ()) result.confidence= 0.84;
  else if (!result.material.field ("title").empty () &&
           !result.identifiers.empty ()) result.confidence= 0.78;
  else if (!result.material.field ("title").empty () &&
           result.material.item_type != "document") result.confidence= 0.82;
  else if (!result.material.field ("title").empty ()) result.confidence= 0.62;
  bool unrecognized= result.material.field ("title").empty ();
  if (unrecognized) {
    set_field (result.material, "title", "Untitled", "fallback", 0.0);
    result.confidence= 0.0;
    result.diagnostics.push_back (
      "No trustworthy title was recognized; manual review is required");
  }
  result.material.review_state= unrecognized
    ? "unrecognized"
    : (result.confidence >= 0.85 ? "ready" : "needs_review");
  return true;
}
