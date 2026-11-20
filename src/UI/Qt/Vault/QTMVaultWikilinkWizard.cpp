/******************************************************************************
* MODULE     : QTMVaultWikilinkWizard.cpp
* DESCRIPTION: Vault wikilink insertion wizard
* COPYRIGHT  : (C) 2026 Felix
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "UI/Qt/Vault/QTMVaultWikilinkWizard.hpp"
#include "boot.hpp"
#include "UI/Qt/Widgets/QTMCompletingComboBox.hpp"
#include "UI/Qt/Vault/QTMVaultAnchorModel.hpp"
#include "UI/Qt/Vault/QTMVaultArtifactPage.hpp"
#include "UI/Qt/Vault/QTMVaultAvailablePage.hpp"
#include "UI/Qt/Widgets/QTMChoiceNavigation.hpp"
#include "UI/Qt/Vault/QTMVaultLinkModel.hpp"
#include "UI/Qt/Vault/QTMVaultPreviewBuilder.hpp"
#include "UI/Qt/Vault/QTMVaultPreviewWidget.hpp"
#include "UI/Qt/Vault/QTMVaultSearch.hpp"
#include "UI/Qt/Vault/QTMVaultSearchWorker.hpp"
#include "Domains/Knowledge/enunciation_model.hpp"
#include "Domains/Vault/vault_node_location.hpp"
#include "Document/Convert/Xml/document_file_codec.hpp"
#include "Document/Model/heading_word_count.hpp"
#include "namespaces.hpp"
#include "new_buffer.hpp"
#include "node_metadata.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include "tree_search.hpp"
#include "vault.hpp"
#include <QApplication>
#include <QPointer>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QEvent>
#include <QFontMetrics>
#include <QFileInfo>
#include <QMap>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include "UI/Qt/Vault/QTMVaultMatchFormat.hpp"
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QShortcut>
#include <QShowEvent>
#include <QSizePolicy>
#include <QSplitter>
#include <QTimer>
#include <QVariant>
#include <QTextBoundaryFinder>
#include <QThreadPool>
#include <QWizard>
#include <QWizardPage>
#include <algorithm>
#include <set>
#include <vector>

namespace {

static constexpr const char* wikilink_search_case_pref=
  "vault wikilink inserter case insensitive search";
static constexpr const char* wikilink_search_mode_pref=
  "vault wikilink inserter search mode";
static constexpr const char* wikilink_search_fuzzy_pref=
  "vault wikilink inserter fuzzy search";
static constexpr const char* wikilink_display_template_file_pref=
  "vault wikilink display template file";
static constexpr const char* wikilink_display_template_heading_pref=
  "vault wikilink display template heading";
static constexpr const char* wikilink_display_template_anchor_pref=
  "vault wikilink display template anchor";

static void
preserveCheckboxLabel (QCheckBox* checkbox) {
  checkbox->setSizePolicy (QSizePolicy::Minimum, QSizePolicy::Preferred);
}

static void
configurePreviewTitle (QLabel* label) {
  label->setWordWrap (true);
  label->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Preferred);
}

static void
setBoundedSubTitle (QWizardPage* page, const QString& prefix,
                    const QString& value) {
  QString full= prefix + value;
  int windowWidth= page->window () == nullptr ? 0 : page->window ()->width ();
  int available= std::clamp (windowWidth - 160, 480, 900);
  QFontMetrics metrics (page->font ());
  int valueWidth= std::max (160, available - metrics.horizontalAdvance (prefix));
  page->setSubTitle (prefix + metrics.elidedText (
    value, Qt::ElideMiddle, valueWidth));
  page->setToolTip (full);
}

struct WikilinkDisplayContext {
  QString kind;
  QString type;
  QString content;
  QString relPath;
  QString stem;
  QString absolutePath;
  QString name, attribution, year, summary, number;
  bool numbered= false;
};

static int
path_top_index (path p) {
  if (is_nil (p)) return 0;
  return p->item;
}

static QString
titlecase_first (QString s) {
  if (s.isEmpty ()) return s;
  s[0]= s[0].toUpper ();
  return s;
}

static QString
locase_first (QString s) {
  if (s.isEmpty ()) return s;
  s[0]= s[0].toLower ();
  return s;
}

static QString
absolute_vault_path (const QString& relPath) {
  QString root= to_qstring (concretize (vault_get_root ()));
  if (root.isEmpty ()) return relPath;
  return QDir (root).absoluteFilePath (relPath);
}

static WikilinkDisplayContext
wikilink_display_context (const QString& relPath, const QString& anchor) {
  WikilinkDisplayContext c;
  c.kind= "anchor";
  c.type= "anchor";
  c.relPath= relPath;
  c.stem= file_display_stem (relPath);
  c.absolutePath= absolute_vault_path (relPath);

  QString key= anchor_pair_key (anchor);
  if (anchor.trimmed ().isEmpty ()) {
    c.kind= "file";
    c.type= "file";
    c.content= c.stem;
    return c;
  }

  QRegularExpression headingRe ("^H([1-5])\\s+(.+)$");
  QRegularExpressionMatch headingMatch= headingRe.match (key);
  if (headingMatch.hasMatch ()) {
    c.kind= "heading";
    c.type= "H" + headingMatch.captured (1);
    c.content= headingMatch.captured (2).trimmed ();
    return c;
  }

  int colon= key.indexOf (":");
  if (colon >= 0) {
    c.type= key.left (colon).trimmed ().toLower ();
    c.content= key.mid (colon + 1).trimmed ();
  }
  else {
    c.content= key.trimmed ();
  }
  if (c.content.isEmpty ()) c.content= clean_anchor_display (anchor);
  return c;
}

static QString
wikilink_display_template_for_kind (const QString& kind) {
  const char* key= wikilink_display_template_anchor_pref;
  const char* fallback= "%NAME%";
  if (kind == "file") {
    key= wikilink_display_template_file_pref;
    fallback= "%FILESTEM%";
  }
  else if (kind == "heading") {
    key= wikilink_display_template_heading_pref;
    fallback= "%NAME%";
  }
  return to_qstring (get_preference (key, fallback));
}

static QString
apply_wikilink_display_template (const QString& templ,
                                 const WikilinkDisplayContext& c) {
  QString out;
  const QMap<QString, QString> replacements {
    {"TYPE", c.type}, {"NAME", c.name}, {"ATTRIBUTION", c.attribution},
    {"YEAR", c.year}, {"FILESTEM", c.stem},
    {"FILENAME", QFileInfo (c.relPath).fileName ()}, {"FILEPATH", c.relPath},
    {"NUMBER", c.number}, {"SUMMARY", c.summary}};
  out.reserve (templ.size () + c.content.size ());
  for (int i=0; i<templ.size (); i++) {
    QChar ch= templ[i];
    if (ch != '%' || i + 1 >= templ.size ()) {
      out += ch;
      continue;
    }
    QChar code= templ[++i];
    if (code != '%') {
      const int end= templ.indexOf ('%', i);
      if (end >= 0) {
        const auto token= templ.mid (i, end-i);
        const auto found= replacements.constFind (token);
        if (found != replacements.cend ()) {
          out += *found;
          i= end;
          continue;
        }
        if (token.size () > 1 && std::all_of (token.begin (), token.end (),
              [] (QChar ch) { return ch.isUpper () || ch == '_'; })) {
          out += '%' + token + '%';
          i= end;
          continue;
        }
      }
    }
    if (code == '%') out += '%';
    else if (code == 't') out += c.type;
    else if (code == 'T') out += titlecase_first (c.type);
    else if (code == 'f') out += c.stem;
    else if (code == 'F') out += c.relPath;
    else if (code == 'p') out += c.absolutePath;
    else if (code == 'c') out += c.content;
    else if (code == 'C') out += titlecase_first (c.content);
    else if (code == 's') out += locase_first (c.content);
    else {
      out += '%';
      out += code;
    }
  }
  return out.trimmed ();
}

static QString
default_wikilink_display_text (const QString& relPath,
                               const QString& anchor) {
  WikilinkDisplayContext c= wikilink_display_context (relPath, anchor);
  c.name= c.content;
  QString text= apply_wikilink_display_template (
    wikilink_display_template_for_kind (c.kind), c);
  if (!text.isEmpty ()) return text;
  if (c.kind == "file") return c.stem;
  if (!c.content.isEmpty ()) return c.content;
  return clean_anchor_display (anchor);
}

static QString first_sentence (QString text) {
  text= text.simplified ();
  QTextBoundaryFinder sentence (QTextBoundaryFinder::Sentence, text);
  const int end= sentence.toNextBoundary ();
  if (end > 0) text.truncate (end);
  text= text.trimmed ();
  QTextBoundaryFinder graphemes (QTextBoundaryFinder::Grapheme, text);
  for (int i=0; i<160; ++i)
    if (graphemes.toNextBoundary () < 0) return text;
  if (graphemes.position () < text.size ()) text= text.left (graphemes.position ()) + "...";
  return text;
}

static WikilinkDisplayContext source_display_context (const athena::node_location::item& item) {
  namespace en= athena::enunciation;
  const tree source= athena::document::decode_native_xml_bytes (
    item.fragment_xml, athena::document::xml_kind::fragment).document;
  auto c= wikilink_display_context (QString::fromStdString (item.candidates.front ().file), {});
  c.kind= "anchor";
  c.type= is_atomic (source) ? "Paragraph" : titlecase_first (to_qstring (as_string (L(source))));
  tree body= source;
  if (en::is_canonical (source)) {
    c.type= QString::fromStdString (en::standard_registry ().display_name (source));
    QStringList names, attributions;
    for (const auto& field: en::title_fields (source, "name")) names << vault_source_text (field);
    for (const auto& field: en::title_fields (source, "attribution")) attributions << vault_source_text (field);
    c.name= names.join (", ");
    c.attribution= attributions.join (", ");
    const auto& properties= athena::node::get (source)->properties;
    const auto field= [&] (const std::string& key) -> const athena::node::property* {
      const auto found= properties.find (key);
      return found == properties.end () ? nullptr : &found->second;
    };
    if (const auto* value= field ("year"))
      if (const auto* text= std::get_if<std::string> (&value->data)) c.year= QString::fromStdString (*text);
    if (const auto* value= field ("numbered"))
      if (const auto* numbered= std::get_if<bool> (&value->data)) c.numbered= *numbered;
    if (const auto* render= en::standard_registry ().rendering (source))
      if (render->title_mode == "complete") c.numbered= false;
    body= source[0];
  }
  else if (athena_heading_level (source) > 0) {
    c.kind= "heading";
    c.type= "Heading";
    c.name= vault_source_text (source);
    c.numbered= !to_qstring (as_string (L(source))).endsWith ('*');
  }
  else if (is_func (source, DOCUMENT) && item.candidates.front ().where.size () <= 2) {
    c.kind= "file";
    c.type= "Document";
    c.name= c.stem;
  }
  c.summary= first_sentence (vault_source_text (body));
  c.content= !c.name.isEmpty () ? c.name : c.type + ": " + c.summary;
  return c;
}

static QObject* resolve_wikilink_display (QObject* owner, const QString& id,
    std::function<void (QString, QString, QString)> completed) {
  auto* request= new QObject (owner);
  QPointer<QObject> guard (request);
  auto cancelled= std::make_shared<std::atomic<bool>> (false);
  QObject::connect (request, &QObject::destroyed, [cancelled] { *cancelled= true; });
  auto finish= [guard, completed= std::move (completed)] (QString path, QString text, QString error) {
    if (!guard) return;
    completed (path, text, error);
    if (guard) guard->deleteLater ();
  };
  vault_resolve_source_ids (request, {id}, [guard, cancelled, finish] (auto answer, QString error) {
    if (!guard) return;
    if (!error.isEmpty ()) { finish ({}, {}, error); return; }
    try {
      auto c= source_display_context (answer->items.front ());
      const QString format= wikilink_display_template_for_kind (c.kind);
      auto render= [c, format, finish] (const QString& number, const QString& error) mutable {
        c.number= number;
        QString text= apply_wikilink_display_template (format, c);
        if (text.isEmpty ()) text= c.content;
        finish (c.relPath, text, error);
      };
      if (!c.numbered || !format.contains ("%NUMBER%")) { render ({}, {}); return; }
      auto vault= vault_capture_context ();
      QThreadPool::globalInstance ()->start ([vault, target= answer->items.front (), cancelled, render] () mutable {
        QString number, error;
        try { number= QString::fromStdString (athena::node_location::source_number (vault, target, *cancelled)); }
        catch (const std::exception& e) { error= QString::fromUtf8 (e.what ()); }
        QMetaObject::invokeMethod (qApp, [render, number, error] () mutable { render (number, error); }, Qt::QueuedConnection);
      });
    }
    catch (const std::exception& e) { finish ({}, {}, QString::fromUtf8 (e.what ())); }
  });
  return request;
}

static bool
is_heading_anchor_key (const QString& key) {
  static const QRegularExpression headingRe ("^H[1-6]\\s+.+$");
  return headingRe.match (key).hasMatch ();
}

static bool
is_aofm_paragraph_anchor_pair (const TransclusionAnchorPair& pair) {
  QString key= anchor_pair_key (pair.upper);
  if (key.isEmpty ()) return false;
  if (is_heading_anchor_key (key)) return false;
  return !key.contains (":");
}

static void
collect_aofm_paragraph_matches (std::vector<VaultContentMatch>& out, tree body,
                                tree query, path base, int limit,
                                bool caseInsensitive, bool fuzzy) {
  if (limit <= 0 || is_atomic (body)) return;
  if (!is_func (body, DOCUMENT)) {
    append_content_matches (out, body, query, base, limit,
                            caseInsensitive, fuzzy);
    return;
  }

  std::vector<WikilinkAnchorEntry> anchors;
  collect_anchors (body, base, anchors);
  std::vector<TransclusionAnchorPair> pairs=
    collect_transclusion_pairs (anchors);

  int found= 0;
  for (const TransclusionAnchorPair& pair: pairs) {
    if (found >= limit) return;
    if (!is_aofm_paragraph_anchor_pair (pair)) continue;

    int first= path_top_index (pair.upperWhere) + 1;
    int last = path_top_index (pair.lowerWhere);
    if (first < 0) first= 0;
    if (last > N(body)) last= N(body);
    if (first >= last) continue;

    for (int i= first; i<last; i++) {
      if (found >= limit) break;
      size_t before= out.size ();
      append_content_matches (out, body[i], query, base * i, limit - found,
                              caseInsensitive, fuzzy);
      found += (int) (out.size () - before);
    }
  }
}

enum WikilinkWizardPageId {
  WikilinkModePageId= 0,
  WikilinkFilePageId= 1,
  WikilinkAnchorPageId= 2,
  WikilinkSearchPageId= 3,
  WikilinkArtifactPageId= 4,
  WikilinkAvailablePageId= 5
};

class QTMVaultWikilinkWizard;

class WikilinkModePage : public QWizardPage {
public:
  WikilinkModePage (QWidget* parent= nullptr);
  int nextId () const override;

  QRadioButton* fileFirstRadio;
  QRadioButton* searchRadio;
  QRadioButton* artifactRadio;
  QRadioButton* availableRadio;
};

class WikilinkFilePage : public QWizardPage {
public:
  WikilinkFilePage (QWidget* parent= nullptr);
  void initializePage () override;
  bool validatePage () override;
  bool eventFilter (QObject* watched, QEvent* event) override;

  void updateList ();
  void moveSelection (int delta);
  bool completeFromSelection ();

  QLineEdit*   searchEdit;
  QListWidget* fileList;
};

class WikilinkAnchorPage : public QWizardPage {
public:
  WikilinkAnchorPage (QWidget* parent= nullptr);
  int nextId () const override;
  void initializePage () override;
  bool validatePage () override;
  bool eventFilter (QObject* watched, QEvent* event) override;
  void showEvent (QShowEvent* event) override;

  void updateList ();
  void updateCurrentPreview ();
  void updateDefaultDisplayText ();
  void moveFieldFocus (bool backward);

  QLineEdit*   searchEdit;
  QCheckBox*   caseInsensitiveCheck;
  QCheckBox*   fuzzyCheck;
  QListWidget* anchorList;
  QLineEdit*   displayEdit;
  QLabel*      previewTitle;
  QWidget*     previewHost;
  WikilinkPreview preview;
  std::vector<WikilinkAnchorEntry> anchors;
  std::vector<VaultSourceTarget> sourceTargets;
  tree        fileBody;
  QPointer<QObject> displayRequest;
  bool        displayTouched;
};

class WikilinkSearchPage : public QWizardPage {
public:
  WikilinkSearchPage (QWidget* parent= nullptr);
  int nextId () const override;
  void initializePage () override;
  bool validatePage () override;
  void showEvent (QShowEvent* event) override;

  void refreshNamespaces ();
  QString selectedNamespace () const;
  QString selectedEnunciation () const;
  bool caseInsensitiveSearch () const;
  bool fuzzySearch () const;
  void startSearch ();
  ~WikilinkSearchPage () override { if (searchTask) searchTask->cancelled= true; }
  void cleanupPage () override {
    ++searchGeneration;
    if (searchTask) searchTask->cancelled= true;
    stopButton->setEnabled (false);
    searchButton->setEnabled (true);
    neighborhoodsCheck->setEnabled (true);
    modeCombo->setEnabled (true);
  }
  static int searchFile (tree body, url u, const tree& query,
                         const VaultSearchOptions& options,
                         std::vector<WikilinkSearchResult>& hits);
  void addResult (const WikilinkSearchResult& result);
  void updatePreview (QListWidgetItem* current);
  void updateDefaultDisplayText ();
  bool chooseAnchorItem (QListWidgetItem* item);
  void acceptAnchorItem (QListWidgetItem* item);

  QComboBox*   modeCombo;
  QLineEdit*   queryEdit;
  QComboBox*   namespaceCombo;
  QComboBox*   enunciationCombo;
  QCheckBox*   caseInsensitiveCheck;
  QCheckBox*   fuzzyCheck;
  QCheckBox*   neighborhoodsCheck;
  const url   sourceFile= get_current_buffer_safe ();
  QPushButton* searchButton;
  QPushButton* stopButton;
  QLabel*      statusLabel;
  QProgressBar* progress;
  QListWidget* resultList;
  QListWidget* anchorList;
  QLineEdit*   displayEdit;
  QPushButton* insertButton;
  QLabel*      previewTitle;
  QWidget*     previewHost;
  WikilinkPreview preview;
  std::vector<WikilinkSearchResult> results;
  std::vector<WikilinkAnchorEntry> currentAnchors;
  QPointer<QObject> previewRequest;
  QPointer<QObject> displayRequest;
  bool        displayTouched;
  std::shared_ptr<VaultSearchControl> searchTask;
  unsigned long searchGeneration= 0;
};

class QTMVaultWikilinkWizard : public QWizard {
public:
  QTMVaultWikilinkWizard (QWidget* parent= nullptr);
  void showEvent (QShowEvent* event) override;
  bool validateCurrentPage () override;

  tree getResult () const;
  void setResult (const QString& relPath, const QString& anchor,
                  const QString& displayText, const QString& sourceId= {}, bool customDisplay= false);
  bool selectFileFromPage ();
  bool finishFileFirst ();

  std::vector<WikilinkFileEntry> files;
  QString selectedRelPath;
  url     selectedFileUrl;
  QString selectedAnchor;
  QString displayText;
  QString sourceUuid;
  QPointer<QObject> sourceRequest;
  bool    filesLoaded;
  bool    filesLoadScheduled;
  bool    resultAccepted;

  WikilinkModePage*   modePage;
  WikilinkFilePage*   filePage;
  WikilinkAnchorPage* anchorPage;
  WikilinkSearchPage* searchPage;
  QTMVaultArtifactPage* artifactPage;
  QTMVaultAvailablePage* availablePage;

  void loadFiles ();
  void scheduleLoadFiles ();
};

WikilinkModePage::WikilinkModePage (QWidget* parent)
  : QWizardPage (parent) {
  setTitle ("Insert wikilink");
  setSubTitle ("Choose how to locate the target.");

  fileFirstRadio= new QRadioButton ("Locate a file first", this);
  searchRadio= new QRadioButton ("Locate by search", this);
  artifactRadio= new QRadioButton ("Select an artifact", this);
  availableRadio= new QRadioButton ("Available in current document", this);
  new QTMRadioChoiceNavigation (this, {fileFirstRadio, searchRadio, artifactRadio, availableRadio});
  fileFirstRadio->setChecked (true);

  QVBoxLayout* layout= new QVBoxLayout (this);
  layout->addWidget (fileFirstRadio);
  layout->addWidget (searchRadio);
  layout->addWidget (artifactRadio);
  layout->addWidget (availableRadio);
  layout->addStretch ();
}

int
WikilinkModePage::nextId () const {
  if (availableRadio->isChecked ()) return WikilinkAvailablePageId;
  if (artifactRadio->isChecked ()) return WikilinkArtifactPageId;
  return searchRadio->isChecked () ? WikilinkSearchPageId :
    WikilinkFilePageId;
}

WikilinkFilePage::WikilinkFilePage (QWidget* parent)
  : QWizardPage (parent) {
  setTitle ("Select a file");
  setSubTitle ("Type to filter vault files; Tab or Enter completes the "
               "selected result, and Enter again continues.");

  searchEdit= new QLineEdit (this);
  searchEdit->setPlaceholderText ("Search .ath, .avd and .tm files");
  fileList= new QListWidget (this);
  install_vault_badges (fileList);
  fileList->setAlternatingRowColors (true);

  QVBoxLayout* layout= new QVBoxLayout (this);
  layout->addWidget (searchEdit);
  layout->addWidget (fileList, 1);

  searchEdit->installEventFilter (this);
  fileList->installEventFilter (this);

  connect (searchEdit, &QLineEdit::textChanged,
           this, [this] (const QString&) { updateList (); });
  connect (fileList, &QListWidget::itemDoubleClicked,
           this, [this] (QListWidgetItem*) { wizard ()->next (); });
}

void
WikilinkFilePage::initializePage () {
  QWizardPage::initializePage ();
  static_cast<QTMVaultWikilinkWizard*> (wizard ())->scheduleLoadFiles ();
  updateList ();
  searchEdit->setFocus ();
}

void
WikilinkFilePage::updateList () {
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  fileList->clear ();
  if (!w->filesLoaded) {
    QListWidgetItem* item= new QListWidgetItem ("Loading vault files...");
    item->setFlags (Qt::NoItemFlags);
    fileList->addItem (item);
    searchEdit->setEnabled (false);
    return;
  }
  searchEdit->setEnabled (true);
  string query= from_qstring (searchEdit->text ().trimmed ());

  const auto matches= rank_vault_link_files (w->files, query);

  const int limit= 200;
  int count= 0;
  for (auto m: matches) {
    const WikilinkFileEntry& e= w->files[m.index];
    QListWidgetItem* item= new QListWidgetItem (e.relPath);
    vault_file_badge (item);
    array<fuzzy_rank_field> fields;
    fields << fuzzy_rank_field (e.searchStem, 100) << fuzzy_rank_field (e.searchPath, 35);
    vault_rank_highlight (item, query, e.searchPath, fields);
    item->setData (WikilinkPayloadRole, e.relPath);
    item->setData (WikilinkIndexRole, m.index);
    item->setData (WikilinkCompletionRole, strip_known_extension (e.relPath));
    fileList->addItem (item);
    if (++count >= limit) break;
  }
  if (fileList->count () > 0) fileList->setCurrentRow (0);
}

void
WikilinkFilePage::moveSelection (int delta) {
  int count= fileList->count ();
  if (count <= 0) return;
  int row= fileList->currentRow ();
  if (row < 0) row= delta > 0 ? -1 : 0;
  row= (row + delta + count) % count;
  fileList->setCurrentRow (row);
}

bool
WikilinkFilePage::completeFromSelection () {
  return qtm_commit_list_completion (searchEdit, fileList,
                                     WikilinkCompletionRole);
}

bool
WikilinkFilePage::eventFilter (QObject* watched, QEvent* event) {
  if ((watched == searchEdit || watched == fileList) &&
      event->type () == QEvent::KeyPress) {
    QKeyEvent* key= static_cast<QKeyEvent*> (event);
    if (key->key () == Qt::Key_Up || key->key () == Qt::Key_Down) {
      moveSelection (key->key () == Qt::Key_Up ? -1 : 1);
      return true;
    }
    if ((key->key () == Qt::Key_Return || key->key () == Qt::Key_Enter) &&
        watched == searchEdit && completeFromSelection ())
      return true;
    if (key->key () == Qt::Key_Return || key->key () == Qt::Key_Enter) {
      wizard ()->next ();
      return true;
    }
    if (key->key () == Qt::Key_Tab && watched == searchEdit &&
        !(key->modifiers () & Qt::ShiftModifier) &&
        completeFromSelection ())
      return true;
  }
  return QWizardPage::eventFilter (watched, event);
}

bool
WikilinkFilePage::validatePage () {
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  if (!w->filesLoaded) {
    QMessageBox::information (this, "Insert wikilink",
                              "Vault files are still loading.");
    return false;
  }
  return w->selectFileFromPage ();
}

WikilinkAnchorPage::WikilinkAnchorPage (QWidget* parent)
  : QWizardPage (parent), displayTouched (false) {
  setFinalPage (true);
  setTitle ("Choose a target and display text");
  setSubTitle (vault_get_node_model_version () >= 1 ? "" :
    "Choose an optional label in the file, preview the context, then insert.");

  searchEdit= new QLineEdit (this);
  searchEdit->setPlaceholderText (vault_get_node_model_version () >= 1 ?
    "Filter source objects" : "Filter anchors; leave empty for the whole file");
  caseInsensitiveCheck= new QCheckBox ("Case-insensitive", this);
  fuzzyCheck= new QCheckBox ("Fuzzy", this);
  preserveCheckboxLabel (caseInsensitiveCheck);
  preserveCheckboxLabel (fuzzyCheck);
  caseInsensitiveCheck->setChecked (
    get_preference (wikilink_search_case_pref, "off") == "on");
  fuzzyCheck->setChecked (
    get_preference (wikilink_search_fuzzy_pref, "off") == "on");
  anchorList= new QListWidget (this);
  install_vault_badges (anchorList, searchEdit, caseInsensitiveCheck, fuzzyCheck);
  anchorList->setAlternatingRowColors (true);
  anchorList->setTabKeyNavigation (false);
  anchorList->setMinimumWidth (500);
  displayEdit= new QLineEdit (this);
  previewTitle= new QLabel ("Target", this);
  configurePreviewTitle (previewTitle);
  previewHost= new QWidget (this);
  previewHost->setMinimumHeight (360);
  previewHost->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Expanding);
  QVBoxLayout* previewHostLayout= new QVBoxLayout (previewHost);
  previewHostLayout->setContentsMargins (0, 0, 0, 0);

  QWidget* left= new QWidget (this);
  QVBoxLayout* leftLayout= new QVBoxLayout (left);
  leftLayout->setContentsMargins (0, 0, 0, 0);
  leftLayout->addWidget (new QLabel (vault_get_node_model_version () >= 1 ? "Source object:" : "Anchor:", this));
  leftLayout->addWidget (searchEdit);
  QHBoxLayout* filters= new QHBoxLayout ();
  filters->addWidget (caseInsensitiveCheck);
  filters->addWidget (fuzzyCheck);
  filters->addStretch ();
  leftLayout->addLayout (filters);
  leftLayout->addWidget (anchorList, 1);
  leftLayout->addWidget (new QLabel ("Display text:", this));
  leftLayout->addWidget (displayEdit);

  QWidget* right= new QWidget (this);
  right->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Expanding);
  QVBoxLayout* rightLayout= new QVBoxLayout (right);
  rightLayout->setContentsMargins (0, 0, 0, 0);
  rightLayout->addWidget (previewTitle);
  rightLayout->addWidget (previewHost, 1);

  QSplitter* splitter= new QSplitter (Qt::Horizontal, this);
  splitter->addWidget (left);
  splitter->addWidget (right);
  splitter->setStretchFactor (0, 0);
  splitter->setStretchFactor (1, 1);
  splitter->setSizes (QList<int> () << 560 << 800);

  QVBoxLayout* layout= new QVBoxLayout (this);
  layout->addWidget (splitter, 1);

  searchEdit->installEventFilter (this);
  anchorList->installEventFilter (this);
  displayEdit->installEventFilter (this);
  setTabOrder (searchEdit, anchorList);
  setTabOrder (anchorList, displayEdit);

  connect (searchEdit, &QLineEdit::textChanged,
           this, [this] (const QString&) { updateList (); });
  connect (caseInsensitiveCheck, &QCheckBox::toggled,
           this, [this] (bool enabled) {
             set_preference (wikilink_search_case_pref,
                             enabled ? "on" : "off");
             updateList ();
           });
  connect (fuzzyCheck, &QCheckBox::toggled,
           this, [this] (bool enabled) {
             set_preference (wikilink_search_fuzzy_pref,
                             enabled ? "on" : "off");
             updateList ();
           });
  connect (displayEdit, &QLineEdit::textEdited,
           this, [this] (const QString&) { displayTouched= true; });
  connect (anchorList, &QListWidget::currentItemChanged,
           this, [this] (QListWidgetItem*, QListWidgetItem*) {
             updateCurrentPreview ();
             updateDefaultDisplayText ();
           });
  connect (anchorList, &QListWidget::itemDoubleClicked,
           this, [this] (QListWidgetItem*) {
             QTMVaultWikilinkWizard* w=
               static_cast<QTMVaultWikilinkWizard*> (wizard ());
             if (w->finishFileFirst ())
               QTimer::singleShot (0, w, [w] () { w->accept (); });
           });
}

int
WikilinkAnchorPage::nextId () const {
  return -1;
}

void
WikilinkAnchorPage::initializePage () {
  QWizardPage::initializePage ();
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  setBoundedSubTitle (this, "Target file: ", w->selectedRelPath);

  anchors.clear ();
  sourceTargets.clear ();
  fileBody= tree (DOCUMENT, "");
  displayTouched= false;
  displayEdit->clear ();

  try {
    fileBody= vault_link_source_body (w->selectedFileUrl);
    if (vault_get_node_model_version () >= 1) sourceTargets= vault_source_targets (fileBody);
    else collect_anchors (fileBody, path (), anchors);
  }
  catch (...) {
    fileBody= tree (DOCUMENT, "Preview unavailable.");
  }

  updateList ();
  QTimer::singleShot (0, this, [this] () {
    preview.ensureCreated (previewHost);
    updateCurrentPreview ();
    preview.refresh ();
  });
  QTimer::singleShot (80, this, [this] () {
    preview.ensureCreated (previewHost);
    updateCurrentPreview ();
    preview.refresh ();
  });
  searchEdit->setFocus ();
}

void
WikilinkAnchorPage::showEvent (QShowEvent* event) {
  QWizardPage::showEvent (event);
  QTimer::singleShot (0, this, [this] () {
    preview.ensureCreated (previewHost);
    updateCurrentPreview ();
    preview.refresh ();
  });
  QTimer::singleShot (120, this, [this] () {
    preview.ensureCreated (previewHost);
    updateCurrentPreview ();
    preview.refresh ();
  });
}

void
WikilinkAnchorPage::updateList () {
  anchorList->clear ();
  QString query= searchEdit->text ().trimmed ();

  QListWidgetItem* whole= new QListWidgetItem ("(whole file)");
  whole->setData (WikilinkIndexRole, -1);
  whole->setData (WikilinkPayloadRole, QString ());
  anchorList->addItem (whole);

  if (vault_get_node_model_version () >= 1) {
    whole->setData (WikilinkPayloadRole, QString::fromStdString (athena::node::id (fileBody)));
    // An AVD is a view over source objects, not a new object with its own UUID.
    if (athena::node::id (fileBody).empty ()) delete whole;
    for (int i=0; i<(int) sourceTargets.size (); ++i) {
      const auto& target= sourceTargets[i];
      if (is_nil (target.where) || list_filter_score (target.title, query,
          caseInsensitiveCheck->isChecked (), fuzzyCheck->isChecked ()) < 0) continue;
      auto* item= new QListWidgetItem (target.title, anchorList);
      vault_kind_badge (item, target.kind);
      item->setData (WikilinkIndexRole, i);
      item->setData (WikilinkPayloadRole, target.uuid);
    }
    anchorList->setCurrentRow (0);
    updateCurrentPreview ();
    updateDefaultDisplayText ();
    return;
  }

  std::set<int> pairedLower;
  std::set<int> enunciationUpper;
  for (const TransclusionAnchorPair& pair:
       collect_transclusion_pairs (anchors)) {
    if (!anchor_pair_is_enunciation (pair)) continue;
    pairedLower.insert (pair.lowerIndex);
    enunciationUpper.insert (pair.upperIndex);
  }

  std::vector<std::pair<int,int> > matches;
  for (int i=0; i<(int) anchors.size (); i++) {
    if (pairedLower.count (i) != 0) continue;
    QString text= enunciationUpper.count (i) != 0 ?
      anchor_pair_key (anchors[i].anchor) : anchors[i].anchor;
    int score= list_filter_score (text, query,
                                  caseInsensitiveCheck->isChecked (),
                                  fuzzyCheck->isChecked ());
    if (score >= 0) matches.push_back (std::make_pair (-score, i));
  }
  std::sort (matches.begin (), matches.end (),
             [&] (const std::pair<int,int>& a,
                  const std::pair<int,int>& b) {
               if (a.first != b.first) return a.first < b.first;
               return anchors[a.second].anchor < anchors[b.second].anchor;
             });

  for (auto m: matches) {
    QString text= enunciationUpper.count (m.second) != 0 ?
      anchor_pair_key (anchors[m.second].anchor) : anchors[m.second].anchor;
    QListWidgetItem* item= new QListWidgetItem (text);
    if (enunciationUpper.count (m.second))
      vault_kind_badge (item, anchor_pair_tag (anchors[m.second].anchor));
    item->setData (WikilinkIndexRole, m.second);
    item->setData (WikilinkPayloadRole, anchors[m.second].anchor);
    anchorList->addItem (item);
  }
  if (anchorList->count () > 0) anchorList->setCurrentRow (0);
  updateCurrentPreview ();
  updateDefaultDisplayText ();
}

void
WikilinkAnchorPage::updateCurrentPreview () {
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  QListWidgetItem* item= anchorList->currentItem ();
  int index= item == nullptr ? -1 : item->data (WikilinkIndexRole).toInt ();
  path focus= path ();
  QString title= w->selectedRelPath;
  if (vault_get_node_model_version () >= 1 && index >= 0 && index < (int) sourceTargets.size ()) {
    focus= sourceTargets[index].where;
    title += "  --  " + sourceTargets[index].title;
  }
  if (index >= 0 && index < (int) anchors.size ()) {
    focus= anchors[index].where;
    title += "  --  " + anchors[index].anchor;
  }
  previewTitle->setText (title);
  preview.ensureCreated (previewHost);
  preview.setBody (rebase_preview_images (
    build_preview_from_body (fileBody, focus, nullptr, nullptr), head (w->selectedFileUrl)));
}

void
WikilinkAnchorPage::updateDefaultDisplayText () {
  delete displayRequest.data ();
  if (displayTouched) return;
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  QListWidgetItem* item= anchorList->currentItem ();
  QString anchor= item == nullptr ? QString () :
    item->data (WikilinkPayloadRole).toString ();
  if (vault_get_node_model_version () >= 1) {
    if (anchor.isEmpty ()) { displayEdit->clear (); return; }
    displayRequest= resolve_wikilink_display (this, anchor,
      [this] (QString, QString text, QString error) {
        if (!displayTouched) {
          displayEdit->setText (error.isEmpty () ? text : QString ());
          displayEdit->setToolTip (error);
        }
      });
    return;
  }
  displayEdit->setText (
    default_wikilink_display_text (w->selectedRelPath, anchor));
}

void
WikilinkAnchorPage::moveFieldFocus (bool backward) {
  QWidget* focus= QApplication::focusWidget ();
  if (backward) {
    if (focus == displayEdit)
      anchorList->setFocus ();
    else if (focus == anchorList)
      searchEdit->setFocus ();
    else
      displayEdit->setFocus ();
  }
  else {
    if (focus == searchEdit)
      anchorList->setFocus ();
    else if (focus == anchorList)
      displayEdit->setFocus ();
    else
      searchEdit->setFocus ();
  }
}

bool
WikilinkAnchorPage::eventFilter (QObject* watched, QEvent* event) {
  if ((watched == searchEdit || watched == anchorList || watched == displayEdit) &&
      event->type () == QEvent::KeyPress) {
    QKeyEvent* key= static_cast<QKeyEvent*> (event);
    if (key->key () == Qt::Key_Tab || key->key () == Qt::Key_Backtab) {
      moveFieldFocus (key->key () == Qt::Key_Backtab ||
                      (key->modifiers () & Qt::ShiftModifier));
      return true;
    }
    if (key->key () == Qt::Key_Up || key->key () == Qt::Key_Down) {
      int count= anchorList->count ();
      if (count <= 0) return true;
      int row= anchorList->currentRow ();
      if (row < 0) row= key->key () == Qt::Key_Down ? -1 : 0;
      row= (row + (key->key () == Qt::Key_Up ? -1 : 1) + count) % count;
      anchorList->setCurrentRow (row);
      return true;
    }
  }
  return QWizardPage::eventFilter (watched, event);
}

bool
WikilinkAnchorPage::validatePage () {
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  return w->finishFileFirst ();
}

WikilinkSearchPage::WikilinkSearchPage (QWidget* parent)
  : QWizardPage (parent), displayTouched (false) {
  setFinalPage (true);
  setTitle ("Locate by search");
  setSubTitle (vault_get_node_model_version () >= 1 ? "" :
    "Search the vault, then click a usable { anchor from the preview.");

  queryEdit= new QLineEdit (this);
  queryEdit->setPlaceholderText ("Search text");
  namespaceCombo= new QTMCompletingComboBox (this);
  namespaceCombo->setInsertPolicy (QComboBox::NoInsert);
  namespaceCombo->setMinimumWidth (300);
  namespaceCombo->lineEdit ()->setPlaceholderText ("All namespaces");
  namespaceCombo->lineEdit ()->setClearButtonEnabled (true);
  namespaceCombo->completer ()->setCaseSensitivity (Qt::CaseInsensitive);
  namespaceCombo->completer ()->setFilterMode (Qt::MatchContains);

  enunciationCombo= new QComboBox (this);
  enunciationCombo->addItem ("Any", "");
  enunciationCombo->addItem ("Paragraph", "__athena_paragraph__");
  for (const WikilinkEnunciationFilterEntry& entry: wikilink_enunciation_filters ())
    enunciationCombo->addItem (entry.label, entry.tag);
  enunciationCombo->setMinimumWidth (190);
  caseInsensitiveCheck= new QCheckBox ("Case-insensitive", this);
  caseInsensitiveCheck->setChecked (
    get_preference (wikilink_search_case_pref, "off") == "on");
  fuzzyCheck= new QCheckBox ("Fuzzy", this);
  preserveCheckboxLabel (caseInsensitiveCheck);
  preserveCheckboxLabel (fuzzyCheck);
  fuzzyCheck->setChecked (
    get_preference (wikilink_search_fuzzy_pref, "off") == "on");

  modeCombo= new QComboBox (this);
  modeCombo->setObjectName ("searchMode");
  modeCombo->addItem ("Content matching", int (VaultSearchMode::Content));
  modeCombo->addItem ("Semantic search", int (VaultSearchMode::Semantic));
  modeCombo->addItem ("Hybrid search", int (VaultSearchMode::Hybrid));
  const string savedMode= get_preference (wikilink_search_mode_pref, "content");
  modeCombo->setCurrentIndex (savedMode == "semantic" ? 1 : savedMode == "hybrid" ? 2 : 0);
  auto updateMatching= [this] () {
    const bool lexical= modeCombo->currentData ().toInt () != int (VaultSearchMode::Semantic);
    caseInsensitiveCheck->setEnabled (lexical);
    fuzzyCheck->setEnabled (lexical);
  };
  updateMatching ();
  connect (modeCombo, qOverload<int> (&QComboBox::currentIndexChanged),
           this, [this, updateMatching] (int) {
             const auto mode= static_cast<VaultSearchMode> (modeCombo->currentData ().toInt ());
             set_preference (wikilink_search_mode_pref,
               mode == VaultSearchMode::Semantic ? "semantic" :
               mode == VaultSearchMode::Hybrid ? "hybrid" : "content");
             updateMatching ();
           });

  searchButton= new QPushButton ("Search", this);
  neighborhoodsCheck= new QCheckBox ("Search in neighborhoods only", this);
  neighborhoodsCheck->setObjectName ("searchNeighborhoodsOnly");
  preserveCheckboxLabel (neighborhoodsCheck);
  neighborhoodsCheck->setChecked (
    get_preference ("wikilink search neighborhoods only", "off") == "on");
  connect (neighborhoodsCheck, &QCheckBox::toggled, this, [] (bool enabled) {
    set_preference ("wikilink search neighborhoods only", enabled ? "on" : "off");
  });
  stopButton= new QPushButton ("Stop", this);
  stopButton->setEnabled (false);
  statusLabel= new QLabel (this);
  statusLabel->setTextFormat (Qt::PlainText);
  statusLabel->setWordWrap (true);
  progress= new QProgressBar (this);
  progress->setRange (0, 1);
  progress->setValue (0);
  resultList= new QListWidget (this);
  install_vault_badges (resultList, queryEdit, caseInsensitiveCheck, fuzzyCheck);
  resultList->setAlternatingRowColors (true);
  resultList->setTabKeyNavigation (false);
  anchorList= new QListWidget (this);
  install_vault_badges (anchorList, queryEdit, caseInsensitiveCheck, fuzzyCheck);
  anchorList->setAlternatingRowColors (true);
  anchorList->setTabKeyNavigation (false);
  displayEdit= new QLineEdit (this);
  insertButton= new QPushButton ("Insert selected target", this);
  previewTitle= new QLabel ("Select a search result to preview it.", this);
  configurePreviewTitle (previewTitle);
  previewHost= new QWidget (this);
  previewHost->setMinimumHeight (360);
  previewHost->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Expanding);
  QVBoxLayout* previewHostLayout= new QVBoxLayout (previewHost);
  previewHostLayout->setContentsMargins (0, 0, 0, 0);

  QHBoxLayout* searchRow= new QHBoxLayout ();
  QLabel* modeLabel= new QLabel ("Mode:", this);
  modeLabel->setBuddy (modeCombo);
  searchRow->addWidget (modeLabel);
  searchRow->addWidget (modeCombo);
  searchRow->addWidget (queryEdit, 1);
  searchRow->addWidget (searchButton);
  searchRow->addWidget (stopButton);

  QGridLayout* filters= new QGridLayout ();
  filters->setColumnStretch (1, 1);
  filters->setColumnStretch (3, 1);
  filters->addWidget (new QLabel ("Within namespace:", this), 0, 0);
  filters->addWidget (namespaceCombo, 0, 1);
  filters->addWidget (new QLabel ("Enunciation:", this), 0, 2);
  filters->addWidget (enunciationCombo, 0, 3);
  filters->addWidget (new QLabel ("Matching:", this), 1, 0);
  QHBoxLayout* matching= new QHBoxLayout ();
  matching->setContentsMargins (0, 0, 0, 0);
  matching->addWidget (caseInsensitiveCheck);
  matching->addSpacing (12);
  matching->addWidget (fuzzyCheck);
  matching->addStretch ();
  filters->addLayout (matching, 1, 1, 1, 3);
  filters->addWidget (neighborhoodsCheck, 2, 1, 1, 3);

  QWidget* left= new QWidget (this);
  QVBoxLayout* leftLayout= new QVBoxLayout (left);
  leftLayout->setContentsMargins (0, 0, 0, 0);
  leftLayout->addWidget (new QLabel ("Occurrences:", this));
  leftLayout->addWidget (resultList, 1);
  leftLayout->addWidget (new QLabel (vault_get_node_model_version () >= 1 ?
    "Source object:" : "Usable wikilink anchors in preview:", this));
  leftLayout->addWidget (anchorList, 1);
  leftLayout->addWidget (new QLabel ("Display text:", this));
  leftLayout->addWidget (displayEdit);
  leftLayout->addWidget (insertButton);

  QWidget* right= new QWidget (this);
  right->setSizePolicy (QSizePolicy::Ignored, QSizePolicy::Expanding);
  QVBoxLayout* rightLayout= new QVBoxLayout (right);
  rightLayout->setContentsMargins (0, 0, 0, 0);
  rightLayout->addWidget (previewTitle);
  rightLayout->addWidget (previewHost, 1);

  QSplitter* splitter= new QSplitter (Qt::Horizontal, this);
  splitter->addWidget (left);
  splitter->addWidget (right);
  splitter->setStretchFactor (0, 0);
  splitter->setStretchFactor (1, 1);
  splitter->setSizes (QList<int> () << 430 << 770);

  QVBoxLayout* layout= new QVBoxLayout (this);
  layout->addLayout (searchRow);
  layout->addLayout (filters);
  layout->addWidget (statusLabel);
  layout->addWidget (progress);
  layout->addWidget (splitter, 1);
  setTabOrder (modeCombo, queryEdit);
  setTabOrder (queryEdit, searchButton);
  setTabOrder (searchButton, namespaceCombo);
  setTabOrder (namespaceCombo, enunciationCombo);
  setTabOrder (enunciationCombo, caseInsensitiveCheck);
  setTabOrder (caseInsensitiveCheck, fuzzyCheck);
  setTabOrder (fuzzyCheck, resultList);
  setTabOrder (resultList, anchorList);
  setTabOrder (anchorList, displayEdit);
  setTabOrder (displayEdit, insertButton);

  connect (searchButton, &QPushButton::clicked,
           this, [this] () { startSearch (); });
  connect (stopButton, &QPushButton::clicked,
           this, [this] () {
             if (searchTask) searchTask->cancelled= true;
             stopButton->setEnabled (false);
             statusLabel->setText ("Stopping search...");
           });
  QShortcut* searchShortcut= new QShortcut (QKeySequence ("Alt+S"), this);
  searchShortcut->setContext (Qt::WidgetWithChildrenShortcut);
  connect (searchShortcut, &QShortcut::activated,
           this, [this] () { startSearch (); });
  QShortcut* stopShortcut= new QShortcut (QKeySequence ("Alt+T"), this);
  stopShortcut->setContext (Qt::WidgetWithChildrenShortcut);
  connect (stopShortcut, &QShortcut::activated,
           this, [this] () {
             if (stopButton->isEnabled ()) stopButton->click ();
           });
  auto insertCurrent= [this] () {
    if (anchorList->currentItem () != nullptr)
      acceptAnchorItem (anchorList->currentItem ());
  };
  QShortcut* insertShortcut= new QShortcut (QKeySequence (Qt::Key_Return),
                                             this);
  insertShortcut->setContext (Qt::WidgetWithChildrenShortcut);
  connect (insertShortcut, &QShortcut::activated, this, insertCurrent);
  QShortcut* keypadInsertShortcut=
    new QShortcut (QKeySequence (Qt::Key_Enter), this);
  keypadInsertShortcut->setContext (Qt::WidgetWithChildrenShortcut);
  connect (keypadInsertShortcut, &QShortcut::activated, this, insertCurrent);
  connect (caseInsensitiveCheck, &QCheckBox::toggled,
           this, [] (bool on) {
             set_preference (wikilink_search_case_pref,
                             on ? string ("on") : string ("off"));
           });
  connect (fuzzyCheck, &QCheckBox::toggled,
           this, [] (bool on) {
             set_preference (wikilink_search_fuzzy_pref,
                             on ? string ("on") : string ("off"));
           });
  connect (resultList, &QListWidget::currentItemChanged,
           this, [this] (QListWidgetItem* current, QListWidgetItem*) {
             updatePreview (current);
           });
  connect (anchorList, &QListWidget::currentItemChanged,
           this, [this] (QListWidgetItem*, QListWidgetItem*) {
             updateDefaultDisplayText ();
           });
  connect (displayEdit, &QLineEdit::textEdited,
           this, [this] (const QString&) { displayTouched= true; });
  connect (insertButton, &QPushButton::clicked,
           this, [this] () { acceptAnchorItem (anchorList->currentItem ()); });
  connect (anchorList, &QListWidget::itemDoubleClicked,
           this, [this] (QListWidgetItem* item) { acceptAnchorItem (item); });
  connect (anchorList, &QListWidget::itemActivated,
           this, [this] (QListWidgetItem* item) { acceptAnchorItem (item); });
}

int
WikilinkSearchPage::nextId () const {
  return -1;
}

void
WikilinkSearchPage::initializePage () {
  QWizardPage::initializePage ();
  refreshNamespaces ();
  caseInsensitiveCheck->setChecked (
    get_preference (wikilink_search_case_pref, "off") == "on");
  fuzzyCheck->setChecked (
    get_preference (wikilink_search_fuzzy_pref, "off") == "on");
  const string savedMode= get_preference (wikilink_search_mode_pref, "content");
  modeCombo->setCurrentIndex (savedMode == "semantic" ? 1 : savedMode == "hybrid" ? 2 : 0);
  queryEdit->setFocus ();
}

void
WikilinkSearchPage::showEvent (QShowEvent* event) {
  QWizardPage::showEvent (event);
  QTimer::singleShot (0, this, [this] () {
    preview.ensureCreated (previewHost);
    updatePreview (resultList->currentItem ());
    preview.refresh ();
  });
  QTimer::singleShot (120, this, [this] () {
    preview.ensureCreated (previewHost);
    updatePreview (resultList->currentItem ());
    preview.refresh ();
  });
}

void
WikilinkSearchPage::refreshNamespaces () {
  QString current= namespaceCombo == nullptr ? QString () :
    namespaceCombo->currentText ().trimmed ();

  QStringList names;
  for (const athena_namespace_definition& ns: athena_namespaces_list ())
    names << to_qstring (ns.name);
  names.removeDuplicates ();
  names.sort (Qt::CaseInsensitive);
  namespaceCombo->clear ();
  namespaceCombo->addItem (QString ());
  namespaceCombo->addItems (names);
  namespaceCombo->setCurrentText (current);
}

QString
WikilinkSearchPage::selectedNamespace () const {
  return namespaceCombo == nullptr ? QString () :
    namespaceCombo->currentText ().trimmed ();
}

QString
WikilinkSearchPage::selectedEnunciation () const {
  if (enunciationCombo == nullptr) return QString ();
  return enunciationCombo->currentData ().toString ().trimmed ();
}

bool
WikilinkSearchPage::caseInsensitiveSearch () const {
  return caseInsensitiveCheck != nullptr && caseInsensitiveCheck->isChecked ();
}

bool
WikilinkSearchPage::fuzzySearch () const {
  return fuzzyCheck != nullptr && fuzzyCheck->isChecked ();
}

int
WikilinkSearchPage::searchFile (
  tree body, url u, const tree& query, const VaultSearchOptions& options,
  std::vector<WikilinkSearchResult>& hits) {
  try {
    std::vector<VaultContentMatch> matches;
    {
      const QString enunciationFilter= options.enunciation;
      bool caseInsensitive= options.caseInsensitive;
      bool fuzzy= options.fuzzy;
      if (options.nodeModel && !enunciationFilter.isEmpty () &&
          enunciationFilter != "__athena_paragraph__") {
        // A typed enunciation search returns source objects, not text leaves.
        // Looking up the deepest UUID at a word hit otherwise links to a
        // nested with/concat inside the Example rather than to the Example.
        const auto& registry= athena::enunciation::standard_registry ();
        const std::string kind= enunciationFilter.toStdString ();
        std::vector<VaultContentMatch> semanticMatches;
        if (options.mode == VaultSearchMode::Semantic)
          vault_search_semantic_matches (body, u, options, semanticMatches);
        for (const VaultSourceTarget& target: vault_source_targets (body)) {
          if (matches.size () >= 200 || vault_search_cancelled ()) break;
          const tree source= subtree (body, target.where);
          if (!registry.matches_filter (source, kind))
            continue;
          std::vector<VaultContentMatch> local;
          if (options.mode == VaultSearchMode::Semantic) {
            for (const auto& hit: semanticMatches)
              if (common (target.where, hit.start) == target.where)
                local.push_back (hit);
          }
          else {
            append_content_matches (local, source, query, path (), 200,
                                    caseInsensitive, fuzzy);
            if (!local.empty ())
              score_search_match_titles (source, query, path (), local,
                                         caseInsensitive, fuzzy);
          }
          if (local.empty ()) continue;
          const auto better= [] (const VaultContentMatch& a,
                                  const VaultContentMatch& b) {
            if (a.semantic || b.semantic)
              return a.semanticScore > b.semanticScore;
            if (a.titleMatchScore != b.titleMatchScore)
              return a.titleMatchScore > b.titleMatchScore;
            if (a.exact != b.exact) return a.exact;
            return a.score > b.score;
          };
          const auto best= std::max_element (local.begin (), local.end (),
            [&] (const VaultContentMatch& a, const VaultContentMatch& b) {
              return better (b, a);
            });
          VaultContentMatch match= *best;
          match.excerpt= vault_hit_excerpt (
            options.mode == VaultSearchMode::Semantic ? body : source, match.start);
          match.start= match.end= target.where;
          match.sourceUuid= target.uuid;
          matches.push_back (std::move (match));
        }
      }
      else if (options.mode == VaultSearchMode::Semantic)
        vault_search_semantic_matches (body, u, options, matches);
      else if (enunciationFilter.isEmpty ()) {
        append_content_matches (matches, body, query, path (), 200,
                                caseInsensitive, fuzzy);
        append_heading_matches (matches, body, query, path (),
                                200 - (int) matches.size (),
                                caseInsensitive, fuzzy);
      }
      else if (enunciationFilter == "__athena_paragraph__")
        collect_aofm_paragraph_matches (matches, body, query, path (), 200,
                                        caseInsensitive, fuzzy);
      else
        collect_enunciation_matches (matches, body, query,
                                      from_qstring (enunciationFilter), path (), 200,
                                     caseInsensitive, fuzzy);
      if (options.mode != VaultSearchMode::Semantic)
        score_search_match_titles (body, query, path (), matches,
                                   caseInsensitive, fuzzy);
    }

    int hitCount= (int) matches.size ();
    if (hitCount <= 0) return 0;

    url root= url_system (from_qstring (options.root));
    QString rel= to_qstring (as_unix_string (delta (root * url (""), u)));
    int occurrence= 1;
    for (const VaultContentMatch& match: matches) {
      WikilinkSearchResult result;
      {
        tree current= body;
        path remaining= match.start;
        const auto& registry= athena::enunciation::standard_registry ();
        for (;;) {
          const auto kind= registry.kind_name (current);
          if (!kind.empty ()) result.kind= QString::fromStdString (kind);
          if (options.nodeModel && match.sourceUuid.isEmpty ()) {
            const auto id= athena::node::id (current);
            if (!id.empty ()) result.sourceUuid= QString::fromStdString (id);
          }
          if (is_nil (remaining) || is_atomic (current) ||
              remaining->item < 0 || remaining->item >= N(current)) break;
          current= current[remaining->item];
          remaining= remaining->next;
        }
        if (!match.sourceUuid.isEmpty ()) result.sourceUuid= match.sourceUuid;
      }
      result.relPath= rel;
      result.file= u;
      result.occurrence= occurrence++;
      result.fileHits= hitCount;
      result.excerpt= match.excerpt.isEmpty () ? vault_hit_excerpt (body, match.start) : match.excerpt;
      result.hitStart= match.start;
      result.hitEnd= match.end;
      result.exact= match.exact;
      result.score= match.score;
      result.titleMatchScore= match.titleMatchScore;
      result.semantic= match.semantic;
      result.semanticScore= match.semanticScore;
      result.identityKey= match.sourceUuid.isEmpty () ?
        vault_search_identity (body, u, match.start) : match.sourceUuid;
      hits.push_back (result);
    }
    return hitCount;
  }
  catch (...) {
    return 0;
  }
}

void
WikilinkSearchPage::startSearch () {
  if (!searchButton->isEnabled ()) return;
  neighborhoodsCheck->setEnabled (false);
  modeCombo->setEnabled (false);
  searchButton->setEnabled (false);
  stopButton->setEnabled (true);
  auto finishSearch= [this] () {
    stopButton->setEnabled (false);
    searchButton->setEnabled (true);
    neighborhoodsCheck->setEnabled (true);
    modeCombo->setEnabled (true);
  };
  results.clear ();
  currentAnchors.clear ();
  resultList->clear ();
  anchorList->clear ();
  displayTouched= false;
  displayEdit->clear ();
  previewTitle->setText ("Select a search result to preview it.");
  preview.ensureCreated (previewHost);
  preview.setBody (tree (DOCUMENT, ""));
  progress->setRange (0, 1);
  progress->setValue (0);

  QString queryText= queryEdit->text ().trimmed ();
  if (queryText.isEmpty ()) {
    statusLabel->setText ("Enter a non-empty search string.");
    finishSearch ();
    return;
  }

  std::vector<url> files;
  refreshNamespaces ();
  string error;
  if (!vault_search_candidate_files (sourceFile, from_qstring (selectedNamespace ()),
                                     neighborhoodsCheck->isChecked (), files, error)) {
    statusLabel->setText (to_qstring (error));
    finishSearch ();
    return;
  }
  if (files.empty ()) {
    statusLabel->setText ("No documents in the selected search scope.");
    finishSearch ();
    return;
  }

  const auto searchMode= static_cast<VaultSearchMode> (modeCombo->currentData ().toInt ());
  VaultSearchOptions options;
  options.mode= searchMode;
  options.nodeModel= vault_get_node_model_version () >= 1;
  options.query= queryText;
  options.root= to_qstring (as_system_string (vault_get_root ()));
  options.enunciation= selectedEnunciation ();
  options.caseInsensitive= caseInsensitiveSearch ();
  options.fuzzy= fuzzySearch ();
  std::vector<std::string> paths;
  paths.reserve (files.size ());
  for (const url& file: files)
    paths.push_back (to_qstring (concretize (file)).toStdString ());
  if (searchTask) searchTask->cancelled= true;
  const auto generation= ++searchGeneration;
  statusLabel->setText (searchMode == VaultSearchMode::Content ?
    "Searching content..." : "Semantic search pending...");
  searchTask= start_vault_ranked_search<WikilinkSearchResult> (
    this, std::move (paths), std::move (options), &WikilinkSearchPage::searchFile,
    [this, generation] (const VaultSearchProgress& p) {
      if (generation != searchGeneration) return;
      progress->setRange (0, p.total);
      progress->setValue (p.completed);
      QString status= p.inspecting ?
        QString ("Inspecting %1/%2 candidate files; %3 occurrence(s) in %4 file(s).")
          .arg (p.completed).arg (p.total).arg (p.hits).arg (p.matchedFiles) :
        QString ("Prefiltering source %1/%2; %3 candidate file(s).")
          .arg (p.completed).arg (p.total).arg (p.candidates);
      if (p.semanticPending) status += "\nSemantic search pending...";
      if (!p.diagnostic.isEmpty ()) status += "\n" + p.diagnostic;
      statusLabel->setText (status);
    },
    [this, finishSearch, generation, searchMode] (std::vector<WikilinkSearchResult> collected,
                          const VaultSearchProgress& p, bool stopped) {
      if (generation != searchGeneration) return;
      QString status= stopped ?
        QString ("Search stopped after %1/%2 files; %3 occurrence(s) in %4 file(s).")
          .arg (p.completed).arg (p.total).arg (p.hits).arg (p.matchedFiles) :
        QString ("%1 occurrence(s) in %2 file(s); structurally inspected %3 files.")
          .arg (p.hits).arg (p.matchedFiles).arg (p.completed);
      if (p.semanticPending) status += "\nSemantic search pending...";
      if (!p.diagnostic.isEmpty ()) status += "\n" + p.diagnostic;
      statusLabel->setText (status);
      if (searchMode == VaultSearchMode::Content) std::stable_sort (
        collected.begin (), collected.end (),
        [] (const WikilinkSearchResult& a, const WikilinkSearchResult& b) {
          if (a.titleMatchScore != b.titleMatchScore)
            return a.titleMatchScore > b.titleMatchScore;
          if (a.exact != b.exact) return a.exact;
          if (a.exact) return false;
          if (a.score != b.score) return a.score > b.score;
          int pathOrder= QString::compare (a.relPath, b.relPath,
                                          Qt::CaseSensitive);
          if (pathOrder != 0) return pathOrder < 0;
          return path_less (a.hitStart, b.hitStart);
        });
      for (const WikilinkSearchResult& hit: collected) addResult (hit);
      if (resultList->count () > 0) {
        resultList->setCurrentRow (0);
        resultList->setFocus ();
      }
      else queryEdit->setFocus ();
      finishSearch ();
    });
}

void
WikilinkSearchPage::addResult (const WikilinkSearchResult& result) {
  results.push_back (result);
  QListWidgetItem* item= new QListWidgetItem (
    (result.excerpt.isEmpty () ? QString () : result.excerpt + "   ") +
    QString ("%1 (%2)").arg (result.relPath).arg (result.occurrence));
  vault_kind_badge (item, result.kind);
  item->setData (WikilinkIndexRole, (int) results.size () - 1);
  QString tooltip= QString ("%1\nOccurrence %2 of %3")
      .arg (result.relPath)
      .arg (result.occurrence)
      .arg (result.fileHits);
  if (result.semantic)
    tooltip += QString ("\nSemantic similarity: %1").arg (result.semanticScore, 0, 'f', 3);
  else if (!result.exact)
    tooltip += QString ("\nFuzzy match: %1%").arg (result.score, 0, 'f', 1);
  item->setToolTip (tooltip);
  resultList->addItem (item);
}

void
WikilinkSearchPage::updatePreview (QListWidgetItem* current) {
  delete previewRequest.data ();
  currentAnchors.clear ();
  anchorList->clear ();
  displayTouched= false;
  displayEdit->clear ();
  if (current == nullptr) {
    previewTitle->setText ("Select a search result to preview it.");
    preview.ensureCreated (previewHost);
    preview.setBody (tree (DOCUMENT, ""));
    return;
  }

  int index= current->data (WikilinkIndexRole).toInt ();
  if (index < 0 || index >= (int) results.size ()) return;

  const WikilinkSearchResult& result= results[index];
  previewTitle->setText (
    QString ("%1  (%2 of %3)")
      .arg (result.relPath)
      .arg (result.occurrence)
      .arg (result.fileHits));

  if (vault_get_node_model_version () >= 1) {
    previewTitle->setText ("Locating source...");
    previewRequest= vault_resolve_source_ids (this, {result.sourceUuid},
      [this, id= result.sourceUuid] (auto answer, QString error) {
        preview.ensureCreated (previewHost);
        if (!error.isEmpty ()) { previewTitle->setText (error); return; }
        try {
          tree body= vault_source_preview (*answer);
          preview.setBody (body);
          const auto targets= vault_source_targets (body);
          const QString title= targets.empty () ? id : targets.front ().title;
          auto* item= new QListWidgetItem (title, anchorList);
          if (!targets.empty ()) vault_kind_badge (item, targets.front ().kind);
          item->setData (WikilinkPayloadRole, id);
          anchorList->setCurrentRow (0);
          updateDefaultDisplayText ();
          previewTitle->setText (QString::fromStdString (answer->items.front ().candidates.front ().file));
        } catch (...) { previewTitle->setText ("Preview unavailable."); }
      });
    return;
  }
  try {
    tree body= vault_link_source_body (result.file);
    int first= 0, last= 0;
    preview.ensureCreated (previewHost);
    preview.setBody (
      build_preview_from_body (body, result.hitStart, &first, &last));

    std::vector<WikilinkAnchorEntry> allAnchors;
    collect_anchors (body, path (), allAnchors);
    std::vector<TransclusionAnchorPair> pairs=
      collect_transclusion_pairs (allAnchors);
    int enclosing= enclosing_anchor_pair_index (pairs, result.hitStart);
    if (enclosing >= 0) {
      int upper= pairs[enclosing].upperIndex;
      if (upper >= 0 && upper < (int) allAnchors.size () &&
          is_wikilink_anchor (allAnchors[upper].anchor))
        currentAnchors.push_back (allAnchors[upper]);
    }
    std::vector<TransclusionAnchorPair> headings=
      collect_heading_anchor_targets (body, path ());
    int heading= heading_anchor_target_index (headings, result.hitStart);
    if (heading >= 0) {
      WikilinkAnchorEntry anchor;
      anchor.anchor= headings[heading].upper;
      anchor.where= headings[heading].upperWhere;
      currentAnchors.push_back (anchor);
    }
    for (const WikilinkAnchorEntry& a: allAnchors) {
      int top= path_top_index (a.where);
      bool duplicate= false;
      for (const WikilinkAnchorEntry& current: currentAnchors)
        if (current.where == a.where) {
          duplicate= true;
          break;
        }
      if (!duplicate && top >= first && top < last &&
          is_wikilink_anchor (a.anchor))
        currentAnchors.push_back (a);
    }
  }
  catch (...) {
    preview.ensureCreated (previewHost);
    preview.setBody (tree (DOCUMENT, "Preview unavailable."));
  }

  if (currentAnchors.empty ()) {
    QListWidgetItem* item= new QListWidgetItem ("No usable { anchor in this preview.");
    item->setFlags (item->flags () & ~Qt::ItemIsEnabled);
    anchorList->addItem (item);
    return;
  }

  for (int i=0; i<(int) currentAnchors.size (); i++) {
    QListWidgetItem* item= new QListWidgetItem (currentAnchors[i].anchor);
    item->setData (WikilinkIndexRole, i);
    anchorList->addItem (item);
  }
  if (anchorList->count () > 0) anchorList->setCurrentRow (0);
  updateDefaultDisplayText ();
}

void
WikilinkSearchPage::updateDefaultDisplayText () {
  delete displayRequest.data ();
  if (displayTouched) return;
  QListWidgetItem* item= anchorList->currentItem ();
  if (item == nullptr || !(item->flags () & Qt::ItemIsEnabled)) {
    displayEdit->clear ();
    return;
  }
  if (vault_get_node_model_version () >= 1) {
    displayRequest= resolve_wikilink_display (this, item->data (WikilinkPayloadRole).toString (),
      [this] (QString, QString text, QString error) {
        if (!displayTouched) {
          displayEdit->setText (error.isEmpty () ? text : QString ());
          displayEdit->setToolTip (error);
        }
      });
    return;
  }
  int anchorIndex= item->data (WikilinkIndexRole).toInt ();
  if (anchorIndex < 0 || anchorIndex >= (int) currentAnchors.size ()) {
    displayEdit->clear ();
    return;
  }
  QListWidgetItem* resultItem= resultList->currentItem ();
  int resultIndex= resultItem == nullptr ? -1 :
    resultItem->data (WikilinkIndexRole).toInt ();
  QString relPath= resultIndex >= 0 && resultIndex < (int) results.size ()
    ? results[resultIndex].relPath : QString ();
  QString text= default_wikilink_display_text (
    relPath, currentAnchors[anchorIndex].anchor);
  displayEdit->setText (text);
}

bool
WikilinkSearchPage::chooseAnchorItem (QListWidgetItem* item) {
  if (item == nullptr || !(item->flags () & Qt::ItemIsEnabled)) return false;
  QListWidgetItem* resultItem= resultList->currentItem ();
  if (resultItem == nullptr) return false;
  int resultIndex= resultItem->data (WikilinkIndexRole).toInt ();
  int anchorIndex= item->data (WikilinkIndexRole).toInt ();
  if (vault_get_node_model_version () >= 1) {
    if (resultIndex < 0 || resultIndex >= (int) results.size ()) return false;
    auto* w= static_cast<QTMVaultWikilinkWizard*> (wizard ());
    w->setResult (results[resultIndex].relPath, {},
                  displayEdit->text ().trimmed ().isEmpty () ? item->text () : displayEdit->text ().trimmed (),
                  item->data (WikilinkPayloadRole).toString (), displayTouched);
    return w->resultAccepted;
  }
  if (resultIndex < 0 || resultIndex >= (int) results.size () ||
      anchorIndex < 0 || anchorIndex >= (int) currentAnchors.size ())
    return false;

  const WikilinkSearchResult& result= results[resultIndex];
  QString anchor= currentAnchors[anchorIndex].anchor;
  QString text= displayEdit->text ().trimmed ();
  if (text.isEmpty ())
    text= default_wikilink_display_text (result.relPath, anchor);
  if (text.isEmpty ()) text= anchor;

  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  w->setResult (result.relPath, anchor, text);
  return true;
}

void
WikilinkSearchPage::acceptAnchorItem (QListWidgetItem* item) {
  if (!chooseAnchorItem (item)) return;
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  QTimer::singleShot (0, w, [w] () { w->accept (); });
}

bool
WikilinkSearchPage::validatePage () {
  QTMVaultWikilinkWizard* w=
    static_cast<QTMVaultWikilinkWizard*> (wizard ());
  if (w->resultAccepted) return true;
  if (chooseAnchorItem (anchorList->currentItem ())) return true;
  if (w->sourceRequest) return false;
  QMessageBox::information (this, "Insert wikilink",
                            "Select a target in the search preview first.");
  return false;
}

QTMVaultWikilinkWizard::QTMVaultWikilinkWizard (QWidget* parent)
  : QWizard (parent), filesLoaded (false), filesLoadScheduled (false),
    resultAccepted (false) {
  setWindowTitle ("Insert Wikilink");
  connect (this, &QWizard::currentIdChanged, this,
           [this] { delete sourceRequest.data (); });
  connect (this, &QDialog::rejected, this,
           [this] { delete sourceRequest.data (); });
  resize (1220, 780);
  setOption (QWizard::NoBackButtonOnStartPage, true);

  modePage= new WikilinkModePage (this);
  filePage= new WikilinkFilePage (this);
  anchorPage= new WikilinkAnchorPage (this);
  searchPage= new WikilinkSearchPage (this);
  artifactPage= new QTMVaultArtifactPage (
    QTMVaultArtifactUsage::Wikilink, wikilink_search_case_pref,
    wikilink_search_fuzzy_pref, this);
  artifactPage->setSelectionHandler (
    [this] (const QTMVaultArtifactSelection& selection) {
      QString display= selection.wikilink_uuid.isEmpty () ? default_wikilink_display_text (
        selection.relative_path, selection.upper_anchor) : selection.display_text;
      if (display.isEmpty ()) display= selection.display_text;
      setResult (selection.relative_path, selection.upper_anchor,
                 display, selection.wikilink_uuid);
      return resultAccepted;
    });

  availablePage= new QTMVaultAvailablePage (this);
  availablePage->setSelectionHandler (
    [this] (const QTMVaultArtifactSelection& selection) {
      setResult (selection.relative_path, selection.upper_anchor,
                 selection.display_text, selection.wikilink_uuid);
      return resultAccepted;
    });

  setPage (WikilinkModePageId, modePage);
  setPage (WikilinkFilePageId, filePage);
  setPage (WikilinkAnchorPageId, anchorPage);
  setPage (WikilinkSearchPageId, searchPage);
  setPage (WikilinkArtifactPageId, artifactPage);
  setPage (WikilinkAvailablePageId, availablePage);
  setStartId (WikilinkModePageId);
}

void
QTMVaultWikilinkWizard::showEvent (QShowEvent* event) {
  QWizard::showEvent (event);
  scheduleLoadFiles ();
}

bool
QTMVaultWikilinkWizard::validateCurrentPage () {
  // QWizard::done validates again after the async resolver calls accept().
  // Do not restart resolution and clear its already validated result.
  return resultAccepted || QWizard::validateCurrentPage ();
}

void
QTMVaultWikilinkWizard::loadFiles () {
  files= load_vault_link_files ();
  filesLoaded= true;
}

void
QTMVaultWikilinkWizard::scheduleLoadFiles () {
  if (filesLoaded || filesLoadScheduled) return;
  filesLoadScheduled= true;
  QTimer::singleShot (0, this, [this] () {
    if (filesLoaded) return;
    loadFiles ();
    if (filePage != nullptr) filePage->updateList ();
  });
}

void
QTMVaultWikilinkWizard::setResult (const QString& relPath,
                                   const QString& anchor,
                                   const QString& displayText2,
                                   const QString& sourceId, bool customDisplay) {
  selectedRelPath= relPath;
  selectedAnchor= anchor;
  displayText= displayText2;
  sourceUuid.clear ();
  delete sourceRequest.data ();
  if (vault_get_node_model_version () >= 1) {
    resultAccepted= false;
    const QString id= sourceId;
    if (id.isEmpty ()) {
      QMessageBox::warning (this, "Insert wikilink", "Select a source object with a persistent UUID.");
      return;
    }
    auto finish= [this, id, page= currentId (), customDisplay] (QString path, QString text, QString error) {
        if (currentId () != page || !isVisible ()) return;
        if (!error.isEmpty ()) { QMessageBox::warning (this, "Insert wikilink", error); return; }
        sourceUuid= id;
        selectedRelPath= path;
        if (!customDisplay) displayText= text;
        resultAccepted= true;
        accept ();
      };
    if (customDisplay)
      sourceRequest= vault_resolve_source_ids (this, {id}, [finish] (auto answer, QString error) {
        finish (answer && error.isEmpty () ? QString::fromStdString (answer->items.front ().candidates.front ().file) : QString (), {}, error);
      });
    else sourceRequest= resolve_wikilink_display (this, id, std::move (finish));
    return;
  }
  resultAccepted= vault_get_node_model_version () < 1 || !sourceUuid.isEmpty ();
}

bool
QTMVaultWikilinkWizard::selectFileFromPage () {
  QListWidgetItem* item= filePage->fileList->currentItem ();
  if (item == nullptr && filePage->fileList->count () > 0)
    item= filePage->fileList->item (0);
  if (item == nullptr) {
    QMessageBox::information (this, "Insert wikilink",
                              "Select a file first.");
    return false;
  }

  int index= item->data (WikilinkIndexRole).toInt ();
  if (index < 0 || index >= (int) files.size ()) return false;

  selectedRelPath= files[index].relPath;
  selectedFileUrl= files[index].file;
  selectedAnchor.clear ();
  displayText.clear ();
  return true;
}

bool
QTMVaultWikilinkWizard::finishFileFirst () {
  QListWidgetItem* item= anchorPage->anchorList->currentItem ();
  if (item == nullptr && anchorPage->anchorList->count () > 0)
    item= anchorPage->anchorList->item (0);

  QString anchor;
  if (item != nullptr) anchor= item->data (WikilinkPayloadRole).toString ();

  QString text= anchorPage->displayEdit->text ().trimmed ();
  if (text.isEmpty ())
    text= default_wikilink_display_text (selectedRelPath, anchor);
  if (text.isEmpty ()) text= anchor;

  if (vault_get_node_model_version () >= 1)
    setResult (selectedRelPath, {}, text, anchor, anchorPage->displayTouched && !text.isEmpty ());
  else setResult (selectedRelPath, anchor, text);
  return resultAccepted;
}

tree
QTMVaultWikilinkWizard::getResult () const {
  if (!resultAccepted) return UNINIT;
  tree res (TUPLE);
  res << tree (from_qstring (selectedRelPath));
  res << tree (from_qstring (selectedAnchor));
  res << tree (from_qstring (displayText));
  res << tree (from_qstring (sourceUuid));
  return res;
}

} // namespace

tree
qtm_vault_choose_wikilink (QWidget* parent) {
  QTMVaultWikilinkWizard wizard (parent);
  if (wizard.exec () == QDialog::Accepted) return wizard.getResult ();
  return UNINIT;
}
