// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#include "UI/Qt/Dialogs/QTMPdfExportDialog.hpp"
#include "App/Window/tm_window.hpp"
#include "Document/Convert/Generic/conversion_registry.hpp"
#include "Editor/Commands/insertion_commands.hpp"
#include "Editor/editor.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#include "UI/Qt/Toolkit/qt_widget.hpp"
#include "new_buffer.hpp"
#include "new_view.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QMessageBox>
#include <QPageSize>
#include <QPushButton>
#include <QTabWidget>
#include <QUuid>
#include <QVBoxLayout>

namespace {
struct SheetField {
  QGroupBox* group;
  url buffer;
  widget input;

  SheetField (QVBoxLayout* layout, QString title):
    group (new QGroupBox (title)),
    buffer (from_qstring ("tmfs://aux/pdf-sheet-" + QUuid::createUuid ().toString (QUuid::Id128))),
    input (texmacs_input_widget (tree (DOCUMENT, ""),
      compound ("style", tuple ("generic", "gui-base")), buffer)) {
    layout->addWidget (group);
    auto* column= new QVBoxLayout (group);
    auto* tools= new QHBoxLayout;
    auto* tab= new QPushButton ("Insert tab");
    auto* number= new QPushButton ("Insert sheet number");
    for (auto* button: {tab, number}) {
      button->setFocusPolicy (Qt::NoFocus);
      button->setAutoDefault (false);
      tools->addWidget (button);
    }
    tools->addStretch ();
    column->addLayout (tools);
    auto* field= concrete (input)->as_qwidget (group);
    field->setMinimumHeight (80);
    column->addWidget (field);
    group->setCheckable (true);
    group->setChecked (false);
    QObject::connect (tab, &QPushButton::clicked, group, [target= buffer] {
      qt_with_buffer (target, [] { get_current_editor ()->make_htab ("5mm"); });
    });
    QObject::connect (number, &QPushButton::clicked, group, [target= buffer] {
      qt_with_buffer (target, [] { insertion_make (make_tree_label ("page-the-page")); });
    });
  }

  void store (conversion_options& options, const char* key) const {
    if (!group->isChecked ()) return;
    tree body= get_buffer_body (buffer);
    if (is_func (body, DOCUMENT, 1)) body= body[0];
    if (body == "") return;
    const string xml= conversion_write_fragment (body);
    options[key]= std::string (xml.data (), N(xml));
  }
};
}

void qtm_pdf_export_dialog (const QString& name,
    std::function<void (std::string, bool, conversion_options)> submit) {
  auto* dialog= new QDialog (QApplication::activeWindow ());
  dialog->setAttribute (Qt::WA_DeleteOnClose);
  dialog->setWindowTitle ("Export as PDF");
  auto* layout= new QVBoxLayout (dialog);
  auto* tabs= new QTabWidget;
  layout->addWidget (tabs);
  auto* general= new QWidget;
  tabs->addTab (general, "PDF and layout");
  auto* column= new QVBoxLayout (general);
  auto* output= new QGroupBox ("PDF");
  column->addWidget (output);
  auto* form= new QFormLayout (output);
  form->setRowWrapPolicy (QFormLayout::WrapLongRows);
  auto* embed= new QCheckBox;
  form->addRow ("Embed ATHENA document:", embed);
  auto* plain= new QCheckBox;
  plain->setToolTip ("Omit enunciation backgrounds and use the surrounding text color for links.");
  form->addRow ("Plain color mode:", plain);
  const auto controls= qtm_pdf_controls (form, false);

  auto* sheet= new QGroupBox ("Sheet layout");
  column->addWidget (sheet);
  auto* grid= new QFormLayout (sheet);
  auto* paper= new QComboBox;
  paper->addItem ("Document page size");
  for (auto id: {QPageSize::A3, QPageSize::A4, QPageSize::A5, QPageSize::B5,
                 QPageSize::Letter, QPageSize::Legal, QPageSize::Tabloid}) {
    const QPageSize size (id);
    const auto mm= size.size (QPageSize::Millimeter);
    paper->addItem (QString ("%1 (%2 x %3 mm)").arg (size.name ()).arg (mm.width ()).arg (mm.height ()), mm);
  }
  grid->addRow ("Paper size:", paper);
  auto* orientation= new QComboBox;
  orientation->addItem ("Match document", "match");
  orientation->addItem ("Portrait", "portrait");
  orientation->addItem ("Landscape", "landscape");
  grid->addRow ("Orientation:", orientation);
  auto* count= new QComboBox;
  for (int n: {1, 2, 3, 4, 6, 9}) count->addItem (QString::number (n), n);
  grid->addRow ("Pages per sheet:", count);
  auto* order= new QComboBox;
  order->addItems ({"Across, then down", "Down, then across"});
  grid->addRow ("Page order:", order);
  auto* margins= new QCheckBox ("Sheet margins");
  auto length= [] (double value) {
    auto* box= new QDoubleSpinBox;
    box->setDecimals (1);
    box->setRange (0, 100);
    box->setSuffix (" mm");
    box->setValue (value);
    return box;
  };
  auto* margin= length (10);
  margin->setEnabled (false);
  QObject::connect (margins, &QCheckBox::toggled, margin, &QWidget::setEnabled);
  grid->addRow (margins, margin);
  auto* gap= length (4);
  grid->addRow ("Space between pages:", gap);
  auto update= [=] {
    const bool multi= count->currentData ().toInt () > 1;
    order->setEnabled (multi);
    gap->setEnabled (multi);
    const auto mm= paper->currentData ().toSizeF ();
    margin->setMaximum (mm.isValid () ? qMin (mm.width (), mm.height ()) * 0.4 : 100);
  };
  QObject::connect (count, &QComboBox::currentIndexChanged, dialog, update);
  QObject::connect (paper, &QComboBox::currentIndexChanged, dialog, update);
  update ();
  auto* numbers= new QCheckBox ("Show page number beside each page");
  grid->addRow (numbers);
  column->addStretch ();

  auto* bands= new QWidget;
  tabs->addTab (bands, "Sheet header and footer");
  auto* fields= new QVBoxLayout (bands);
  const SheetField header (fields, "Sheet header"), footer (fields, "Sheet footer");
  auto* buttons= new QDialogButtonBox (QDialogButtonBox::Save | QDialogButtonBox::Cancel);
  buttons->button (QDialogButtonBox::Save)->setText ("Export...");
  layout->addWidget (buttons);
  QObject::connect (buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
  QObject::connect (buttons, &QDialogButtonBox::accepted, dialog, [=] {
    conversion_options options;
    if (plain->isChecked ()) options["plain-color-mode"]= "on";
    options["texmacs->pdf:data-art cover"]= controls.cover->isChecked () ? "on" : "off";
    options["texmacs->pdf:white background"]= controls.background->currentData ().toString ().toStdString ();
    options["texmacs->pdf:version"]= controls.version->currentData ().toString ().toStdString ();
    const auto mm= paper->currentData ().toSizeF ();
    if (mm.isValid ()) {
      options["sheet-width-mm"]= QString::number (mm.width ()).toStdString ();
      options["sheet-height-mm"]= QString::number (mm.height ()).toStdString ();
    }
    options["sheet-orientation"]= orientation->currentData ().toString ().toStdString ();
    options["sheet-count"]= count->currentText ().toStdString ();
    if (order->currentIndex () == 1) options["sheet-order"]= "vertical";
    if (numbers->isChecked ()) options["sheet-numbers"]= "on";
    if (margins->isChecked ()) options["sheet-margin-mm"]= QString::number (margin->value ()).toStdString ();
    if (gap->isEnabled ()) options["sheet-gap-mm"]= QString::number (gap->value ()).toStdString ();
    try {
      header.store (options, "sheet-header");
      footer.store (options, "sheet-footer");
    }
    catch (const std::exception& e) {
      QMessageBox::warning (dialog, "PDF export", QString::fromUtf8 (e.what ()));
      return;
    }
    QFileDialog save (dialog, "Export PDF");
    save.setAcceptMode (QFileDialog::AcceptSave);
    save.setNameFilter ("PDF documents (*.pdf)");
    save.setDefaultSuffix ("pdf");
    save.selectFile (QFileInfo (name).completeBaseName () + ".pdf");
    if (save.exec () != QDialog::Accepted) return;
    submit (save.selectedFiles ().first ().toStdString (), embed->isChecked (), std::move (options));
    dialog->accept ();
  });
  dialog->open ();
}
