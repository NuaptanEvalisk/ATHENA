#include "UI/Qt/Integrations/QTMCodexCompletion.hpp"
#include "athena_platform.hpp"

#if ATHENA_ENABLE_CODEX_BRIDGE

#include "App/Runtime/actor_transport.hpp"
#include "boot.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include "UI/Qt/Vault/QTMVaultPreviewWidget.hpp"
#include "Document/Convert/Generic/conversion_executor.hpp"
#include "Document/Convert/Xml/document_file_codec.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFile>
#include <QPlainTextEdit>
#include <QPointer>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMetaObject>
#include <QProcess>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>

#include <memory>

namespace {

enum class CatalogState { Empty, Loading, Ready, Failed };

CatalogState catalogState= CatalogState::Empty;
QJsonArray catalogModels;
QString catalogError;
QString catalogBridge;
QString catalogHome;
int catalogGeneration= 0;

void
loadModels (const QString& bridge, const QString& home, bool force) {
  if (!force && catalogBridge == bridge && catalogHome == home &&
      (catalogState == CatalogState::Loading ||
       catalogState == CatalogState::Ready))
    return;

  catalogBridge= bridge;
  catalogHome= home;
  catalogModels= QJsonArray ();
  catalogError.clear ();
  catalogState= CatalogState::Loading;
  catalogGeneration++;
  const int requestGeneration= catalogGeneration;

  QProcess* process= new QProcess (QApplication::instance ());
  process->setProcessChannelMode (QProcess::SeparateChannels);
  QObject::connect (
    process, qOverload<int,QProcess::ExitStatus> (&QProcess::finished), process,
    [process, requestGeneration] (int exitCode,
                                  QProcess::ExitStatus exitStatus) {
      if (requestGeneration != catalogGeneration) {
        process->deleteLater ();
        return;
      }
      QByteArray output= process->readAllStandardOutput ();
      QByteArray diagnostics= process->readAllStandardError ();
      QJsonParseError parseError;
      QJsonDocument document= QJsonDocument::fromJson (output, &parseError);
      if (exitStatus == QProcess::NormalExit && exitCode == 0 &&
          parseError.error == QJsonParseError::NoError && document.isArray () &&
          !document.array ().isEmpty ()) {
        catalogModels= document.array ();
        catalogState= CatalogState::Ready;
      }
      else {
        catalogState= CatalogState::Failed;
        catalogError= QString::fromUtf8 (diagnostics).trimmed ();
        if (catalogError.isEmpty ())
          catalogError= parseError.error == QJsonParseError::NoError?
            "Codex returned no available models":
            QString ("Invalid model list from Codex: %1")
              .arg (parseError.errorString ());
      }
      catalogGeneration++;
      process->deleteLater ();
    });
  QObject::connect (
    process, &QProcess::errorOccurred, process,
    [process, requestGeneration] (QProcess::ProcessError error) {
      if (error != QProcess::FailedToStart) return;
      if (requestGeneration != catalogGeneration) {
        process->deleteLater ();
        return;
      }
      catalogState= CatalogState::Failed;
      catalogError= QString ("Could not start Codex bridge: %1")
                       .arg (process->errorString ());
      catalogGeneration++;
      process->deleteLater ();
    });
  process->start (bridge, {"--list-models", "--codex-home", home});
}

QString
modelFastTier (const QJsonObject& model) {
  for (const QJsonValue& value: model.value ("serviceTiers").toArray ()) {
    QJsonObject tier= value.toObject ();
    if (tier.value ("name").toString ().compare ("Fast",
                                                  Qt::CaseInsensitive) == 0)
      return tier.value ("id").toString ();
  }
  return QString ();
}

class QTMCodexCompletionDialog: public QDialog {
public:
  QTMCodexCompletionDialog (const QString& bridge, const QString& home,
                            QWidget* parent)
    : QDialog (parent), bridgePath (bridge), homePath (home),
      rememberChoices (
        get_user_preference ("codex completion remember choices", "off") ==
        "on"),
      rememberedModel (to_qstring (
        get_user_preference ("codex completion model", ""))),
      rememberedEffort (to_qstring (
        get_user_preference ("codex completion effort", ""))),
      rememberedFast (
        get_user_preference ("codex completion fast", "off") == "on") {
    setWindowTitle ("AI completion (custom)");
    setMinimumWidth (520);

    QVBoxLayout* layout= new QVBoxLayout (this);
    QFormLayout* form= new QFormLayout;
    modelCombo= new QComboBox (this);
    modelDescription= new QLabel (this);
    modelDescription->setWordWrap (true);
    effortCombo= new QComboBox (this);
    fastCheck= new QCheckBox ("Use fast service tier", this);
    webSearchCheck= new QCheckBox ("Allow Codex web search", this);
    temporaryBufferCheck=
      new QCheckBox ("Open answer in a temporary buffer", this);
    rememberCheck= new QCheckBox ("Remember last choice", this);
    rememberCheck->setChecked (rememberChoices);
    if (rememberChoices) {
      webSearchCheck->setChecked (
        get_user_preference ("codex completion web search", "off") == "on");
      temporaryBufferCheck->setChecked (
        get_user_preference ("codex completion destination", "document") ==
        "temporary-buffer");
    }
    form->addRow ("Model:", modelCombo);
    form->addRow ("", modelDescription);
    form->addRow ("Reasoning effort:", effortCombo);
    form->addRow ("", fastCheck);
    form->addRow ("", webSearchCheck);
    form->addRow ("", temporaryBufferCheck);
    form->addRow ("", rememberCheck);
    layout->addLayout (form);

    statusLabel= new QLabel (this);
    statusLabel->setWordWrap (true);
    layout->addWidget (statusLabel);

    buttons= new QDialogButtonBox (QDialogButtonBox::Ok |
                                    QDialogButtonBox::Cancel, this);
    reloadButton= buttons->addButton ("Reload models",
                                      QDialogButtonBox::ResetRole);
    layout->addWidget (buttons);
    connect (buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect (buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect (reloadButton, &QPushButton::clicked, this, [this] {
      loadModels (bridgePath, homePath, true);
      refreshCatalog (true);
    });
    connect (modelCombo, qOverload<int> (&QComboBox::currentIndexChanged),
             this, [this] (int) { refreshModelOptions (); });

    observedGeneration= -1;
    refreshCatalog (true);
    QTimer* timer= new QTimer (this);
    timer->setInterval (100);
    connect (timer, &QTimer::timeout, this, [this] {
      if (observedGeneration != catalogGeneration) refreshCatalog (false);
    });
    timer->start ();
  }

  array<string> options () const {
    array<string> result;
    result << from_qstring (modelCombo->currentData ().toString ())
           << from_qstring (effortCombo->currentData ().toString ())
           << from_qstring (fastCheck->isChecked ()? fastTierId: QString ())
           << (webSearchCheck->isChecked ()? string ("on"): string ("off"))
           << (temporaryBufferCheck->isChecked ()?
                 string ("temporary-buffer"): string ("document"))
           << (rememberCheck->isChecked ()? string ("on"): string ("off"));
    return result;
  }

  void saveChoices () const {
    const bool remember= rememberCheck->isChecked ();
    set_user_preference ("codex completion remember choices",
                         remember? "on": "off");
    if (remember) {
      set_user_preference (
        "codex completion model",
        from_qstring (modelCombo->currentData ().toString ()));
      set_user_preference (
        "codex completion effort",
        from_qstring (effortCombo->currentData ().toString ()));
      set_user_preference ("codex completion fast",
                           fastCheck->isChecked ()? "on": "off");
      set_user_preference ("codex completion web search",
                           webSearchCheck->isChecked ()? "on": "off");
      set_user_preference (
        "codex completion destination",
        temporaryBufferCheck->isChecked ()? "temporary-buffer": "document");
    }
    else {
      set_user_preference ("codex completion model", "");
      set_user_preference ("codex completion effort", "");
      set_user_preference ("codex completion fast", "off");
      set_user_preference ("codex completion web search", "off");
      set_user_preference ("codex completion destination", "document");
    }
    save_user_preferences ();
  }

protected:
  QString bridgePath;
  QString homePath;
  QComboBox* modelCombo;
  QLabel* modelDescription;
  QComboBox* effortCombo;
  QCheckBox* fastCheck;
  QCheckBox* webSearchCheck;
  QCheckBox* temporaryBufferCheck;
  QCheckBox* rememberCheck;
  QLabel* statusLabel;
  QDialogButtonBox* buttons;
  QPushButton* reloadButton;
  int observedGeneration;
  QString fastTierId;
  bool rememberChoices;
  QString rememberedModel;
  QString rememberedEffort;
  bool rememberedFast;

  void refreshCatalog (bool force) {
    if (!force && observedGeneration == catalogGeneration) return;
    observedGeneration= catalogGeneration;
    modelCombo->clear ();
    const bool ready= catalogState == CatalogState::Ready;
    modelCombo->setEnabled (ready);
    effortCombo->setEnabled (ready);
    buttons->button (QDialogButtonBox::Ok)->setEnabled (ready);
    reloadButton->setVisible (catalogState == CatalogState::Failed);

    if (catalogState == CatalogState::Loading) {
      modelCombo->addItem ("Loading available models...");
      statusLabel->setText ("ATHENA is loading the model list from Codex.");
      refreshModelOptions ();
      return;
    }
    if (catalogState == CatalogState::Failed) {
      modelCombo->addItem ("Models unavailable");
      statusLabel->setText (catalogError);
      refreshModelOptions ();
      return;
    }
    if (!ready) {
      loadModels (bridgePath, homePath, false);
      refreshCatalog (true);
      return;
    }

    int defaultIndex= 0;
    int rememberedIndex= -1;
    for (const QJsonValue& value: catalogModels) {
      QJsonObject model= value.toObject ();
      QString display= model.value ("displayName").toString ();
      QString id= model.value ("model").toString ();
      if (display.isEmpty ()) display= id;
      modelCombo->addItem (display, id);
      modelCombo->setItemData (modelCombo->count () - 1, model,
                               Qt::UserRole + 1);
      if (model.value ("isDefault").toBool ())
        defaultIndex= modelCombo->count () - 1;
      if (rememberChoices && id == rememberedModel)
        rememberedIndex= modelCombo->count () - 1;
    }
    modelCombo->setCurrentIndex (
      rememberedIndex >= 0? rememberedIndex: defaultIndex);
    statusLabel->clear ();
    refreshModelOptions ();
    if (rememberChoices && fastCheck->isEnabled ())
      fastCheck->setChecked (rememberedFast);
  }

  void refreshModelOptions () {
    QJsonObject model=
      modelCombo->currentData (Qt::UserRole + 1).toJsonObject ();
    QString previous= effortCombo->currentData ().toString ();
    if (previous.isEmpty () && rememberChoices)
      previous= rememberedEffort;
    effortCombo->clear ();
    QString defaultEffort= model.value ("defaultReasoningEffort").toString ();
    int defaultIndex= 0;
    int previousIndex= -1;
    for (const QJsonValue& value:
         model.value ("supportedReasoningEfforts").toArray ()) {
      QJsonObject option= value.toObject ();
      QString effort= option.value ("reasoningEffort").toString ();
      effortCombo->addItem (effort, effort);
      effortCombo->setItemData (effortCombo->count () - 1,
                                option.value ("description").toString (),
                                Qt::ToolTipRole);
      if (effort == defaultEffort) defaultIndex= effortCombo->count () - 1;
      if (effort == previous) previousIndex= effortCombo->count () - 1;
    }
    effortCombo->setCurrentIndex (previousIndex >= 0?
                                   previousIndex: defaultIndex);
    modelDescription->setText (model.value ("description").toString ());
    fastTierId= modelFastTier (model);
    const bool supportsFast= !fastTierId.isEmpty ();
    fastCheck->setEnabled (supportsFast);
    if (!supportsFast) fastCheck->setChecked (false);
    fastCheck->setToolTip (supportsFast? QString ():
      "The selected model does not advertise a fast service tier.");
  }
};

QProcess*
startCompletionProcess (
    const QString& bridge, const QString& home, const QString& input,
    const QString& output, const QString& model, const QString& effort,
    const QString& serviceTier, const QString& webSearch,
    const QStringList& imagePaths, std::function<void (bool, QString)> callback) {
  QProcess* process= new QProcess (QApplication::instance ());
  process->setProcessChannelMode (QProcess::MergedChannels);
  auto completed= std::make_shared<bool> (false);
  auto complete= [process, callback= std::move (callback), completed] () {
    if (*completed) return;
    *completed= true;
    QByteArray diagnostics= process->readAll ();
    if (!diagnostics.isEmpty () &&
        (process->exitStatus () != QProcess::NormalExit ||
         process->exitCode () != 0))
      std_warning << "Codex completion bridge: "
                  << from_qstring (QString::fromUtf8 (diagnostics)) << LF;
    if (callback) callback (process->error () != QProcess::FailedToStart &&
                           process->exitStatus () == QProcess::NormalExit &&
                           process->exitCode () == 0,
                           QString::fromUtf8 (diagnostics));
    process->deleteLater ();
  };
  QObject::connect (
    process, qOverload<int,QProcess::ExitStatus> (&QProcess::finished),
    process, [complete] (int, QProcess::ExitStatus) { complete (); });
  QObject::connect (
    process, &QProcess::errorOccurred, process,
    [complete] (QProcess::ProcessError error) {
      if (error == QProcess::FailedToStart) complete ();
    });
  QStringList arguments {"--one-shot", "--codex-home", home,
                         "--input", input, "--output", output};
  if (!model.isEmpty ()) arguments << "--model" << model;
  if (!effort.isEmpty ()) arguments << "--effort" << effort;
  if (!serviceTier.isEmpty ()) arguments << "--service-tier" << serviceTier;
  if (webSearch == "live") arguments << "--web-search";
  else if (webSearch == "disabled") arguments << "--no-web-search";
  for (const QString& imagePath: imagePaths)
    arguments << "--image" << imagePath;
  process->start (bridge, arguments);
  return process;
}

class AskAiDialog final: public QTMCodexCompletionDialog {
  QPlainTextEdit* prompt_;
  QPushButton* insert_;
  WikilinkPreview preview_;
  QTemporaryDir files_;
  QString selection_;
  QStringList images_;
  QPointer<QProcess> process_;
  std::function<void (std::string)> completed_;
  std::string answer_;
  bool running_= false;

  void run () {
    if (running_ || prompt_->toPlainText ().trimmed ().isEmpty ()) return;
    QFile input (files_.filePath ("prompt.txt"));
    const QByteArray bytes= (selection_ + "\n\nUser request:\n" + prompt_->toPlainText ()).toUtf8 ();
    if (!files_.isValid () || !input.open (QIODevice::WriteOnly) || input.write (bytes) != bytes.size ()) {
      statusLabel->setText (tr ("Could not create the AI request."));
      return;
    }
    input.close ();
    QFile::remove (files_.filePath ("answer.tex"));
    answer_.clear ();
    insert_->setEnabled (false);
    running_= true;
    buttons->button (QDialogButtonBox::Ok)->setEnabled (false);
    statusLabel->setText (tr ("Generating answer..."));
    saveChoices ();
    const auto values= options ();
    QPointer<AskAiDialog> guard (this);
    process_= startCompletionProcess (bridgePath, homePath, input.fileName (),
      files_.filePath ("answer.tex"), to_qstring (values[0]), to_qstring (values[1]),
      to_qstring (values[2]), values[3] == "on" ? "live" : "disabled", images_,
      [guard] (bool success, QString diagnostic) {
        if (!guard) return;
        QFile output (guard->files_.filePath ("answer.tex"));
        if (!success || !output.open (QIODevice::ReadOnly)) {
          guard->ready ({}, diagnostic.isEmpty () ? QObject::tr ("AI request failed.") : diagnostic);
          return;
        }
        const QByteArray latex= output.readAll ();
        QThreadPool::globalInstance ()->start ([guard, latex] {
          std::string xml;
          QString error;
          try {
            if (latex.trimmed ().isEmpty ()) throw std::runtime_error ("AI returned an empty answer.");
            tree body= std::get<tree> (conversion_dispatch (
              string (latex.constData (), latex.size ()), "latex-snippet", "texmacs-tree"));
            xml= athena::document::encode_native_xml_bytes (body,
              athena::document::xml_format_version::v3, athena::document::xml_kind::fragment);
          }
          catch (const std::exception& e) {
            error= QObject::tr ("Could not import AI response: %1")
              .arg (QString::fromUtf8 (e.what ()));
          }
          QMetaObject::invokeMethod (qApp, [guard, xml= std::move (xml), error] {
            if (guard) guard->ready (xml, error);
          }, Qt::QueuedConnection);
        });
      });
  }

  void ready (const std::string& xml, const QString& error) {
    running_= false;
    buttons->button (QDialogButtonBox::Ok)->setEnabled (catalogState == CatalogState::Ready);
    if (!error.isEmpty ()) { statusLabel->setText (error); return; }
    try {
      preview_.setBody (athena::document::decode_native_xml_bytes (
        xml, athena::document::xml_kind::fragment).document);
      answer_= xml;
      insert_->setEnabled (true);
      statusLabel->setText (tr ("Answer ready."));
    }
    catch (const std::exception& e) { statusLabel->setText (QString::fromUtf8 (e.what ())); }
  }
public:
  AskAiDialog (const QString& bridge, const QString& home, QString selection,
               QStringList images, std::function<void (std::string)> completed):
    QTMCodexCompletionDialog (bridge, home, QApplication::activeWindow ()),
    preview_ (this), selection_ (std::move (selection)), images_ (std::move (images)),
    completed_ (std::move (completed)) {
    setWindowTitle (tr ("Ask AI"));
    resize (820, 820);
    temporaryBufferCheck->hide ();
    auto* layout= static_cast<QVBoxLayout*> (this->layout ());
    prompt_= new QPlainTextEdit (this);
    prompt_->setAccessibleName (tr ("Prompt"));
    prompt_->setPlaceholderText (tr ("Prompt"));
    prompt_->setMaximumHeight (160);
    layout->insertWidget (1, prompt_);
    auto* host= new QWidget (this);
    host->setMinimumHeight (260);
    auto* previewLayout= new QVBoxLayout (host);
    previewLayout->setContentsMargins (0, 0, 0, 0);
    layout->insertWidget (layout->count () - 1, host, 1);
    preview_.ensureCreated (host);
    disconnect (buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    buttons->button (QDialogButtonBox::Ok)->setText (tr ("Ask"));
    connect (buttons, &QDialogButtonBox::accepted, this, [this] { run (); });
    insert_= buttons->addButton (tr ("Insert into document"), QDialogButtonBox::ActionRole);
    insert_->setEnabled (false);
    connect (insert_, &QPushButton::clicked, this, [this] {
      auto done= std::move (completed_);
      if (done) done (answer_);
      accept ();
    });
    prompt_->setFocus ();
  }
  ~AskAiDialog () override {
    if (process_) process_->kill ();
    if (completed_) completed_ ({});
  }
};

} // namespace

void qtm_ask_ai (std::string bridge, std::string home, std::string selection,
    std::vector<std::string> images, std::function<void (std::string)> completed) {
  QMetaObject::invokeMethod (qApp,
    [bridge= std::move (bridge), home= std::move (home), selection= std::move (selection),
     images= std::move (images), completed= std::move (completed)] () mutable {
      QStringList paths;
      for (const auto& image: images) paths << QString::fromStdString (image);
      auto* dialog= new AskAiDialog (QString::fromStdString (bridge), QString::fromStdString (home),
        QString::fromStdString (selection), paths, std::move (completed));
      dialog->setAttribute (Qt::WA_DeleteOnClose);
      dialog->open ();
    }, Qt::QueuedConnection);
}

void
qtm_codex_initialize_models (string bridge, string home) {
  QCoreApplication* app= QCoreApplication::instance ();
  if (app != nullptr && QThread::currentThread () != app->thread ()) {
    athena_blob_id bridgeId=
      actor_text_registry::instance ().store (std::move (bridge));
    athena_blob_id homeId=
      actor_text_registry::instance ().store (std::move (home));
    bool queued= QMetaObject::invokeMethod (
      app,
      [bridgeId, homeId] () {
        string queuedBridge=
          actor_text_registry::instance ().take (bridgeId);
        string queuedHome= actor_text_registry::instance ().take (homeId);
        qtm_codex_initialize_models (std::move (queuedBridge),
                                     std::move (queuedHome));
      },
      Qt::QueuedConnection);
    if (!queued) {
      (void) actor_text_registry::instance ().discard (bridgeId);
      (void) actor_text_registry::instance ().discard (homeId);
    }
    return;
  }
  loadModels (to_qstring (bridge), to_qstring (home), false);
}

void
qtm_codex_completion_options (const string& bridge, const string& home,
  std::function<void (std::vector<std::string>)> completed) {
  QCoreApplication* app= QCoreApplication::instance ();
  if (app == nullptr) { completed ({}); return; }
  QString qBridge= to_qstring (bridge);
  QString qHome= to_qstring (home);
  auto show= [qBridge, qHome, completed= std::move (completed)] {
    loadModels (qBridge, qHome, false);
    auto* dialog= new QTMCodexCompletionDialog (qBridge, qHome, QApplication::activeWindow ());
    dialog->setAttribute (Qt::WA_DeleteOnClose);
    QObject::connect (dialog, &QDialog::finished, dialog, [dialog, completed] (int result) {
      std::vector<std::string> values;
      if (result == QDialog::Accepted) {
        dialog->saveChoices ();
        const auto options= dialog->options ();
        for (int i=0; i<N(options); ++i)
          values.emplace_back (options[i].data (), N(options[i]));
      }
      completed (std::move (values));
    });
    dialog->open ();
  };
  if (QThread::currentThread () == app->thread ()) show ();
  else QMetaObject::invokeMethod (app, std::move (show), Qt::QueuedConnection);
}

void
qtm_codex_run_completion_async (
    string bridge, string home, string input, string output, string model,
    string effort, string service_tier, string web_search,
    array<string> image_paths, command callback) {
  QCoreApplication* app= QCoreApplication::instance ();
  auto completion= std::make_shared<command> (std::move (callback));
  if (app == nullptr) {
    (*completion) ();
    return;
  }

  QString qBridge= to_qstring (bridge);
  QString qHome= to_qstring (home);
  QString qInput= to_qstring (input);
  QString qOutput= to_qstring (output);
  QString qModel= to_qstring (model);
  QString qEffort= to_qstring (effort);
  QString qServiceTier= to_qstring (service_tier);
  QString qWebSearch= to_qstring (web_search);
  QStringList qImagePaths;
  for (int i=0; i<N(image_paths); ++i)
    qImagePaths << to_qstring (image_paths[i]);

  auto launch= [qBridge, qHome, qInput, qOutput, qModel, qEffort,
                qServiceTier, qWebSearch, qImagePaths,
                completion] () mutable {
    startCompletionProcess (
      qBridge, qHome, qInput, qOutput, qModel, qEffort,
      qServiceTier, qWebSearch, qImagePaths,
      [completion] (bool, QString) { (*completion) (); });
  };
  if (QThread::currentThread () == app->thread ()) {
    launch ();
    return;
  }
  if (!QMetaObject::invokeMethod (app, std::move (launch), Qt::QueuedConnection))
    (*completion) ();
}
#else
#include "tm_ostream.hpp"

void qtm_codex_initialize_models (string, string) {}
void qtm_ask_ai (std::string, std::string, std::string,
  std::vector<std::string>, std::function<void (std::string)> completed) {
  completed ({});
}
void qtm_codex_completion_options (const string&, const string&,
  std::function<void (std::vector<std::string>)> completed) {
  completed ({});
}
void qtm_codex_run_completion_async (
    string, string, string, string, string, string, string, string,
    array<string>, command callback) {
  std_warning << "Codex completion is not available on this platform" << LF;
  callback ();
}
#endif
