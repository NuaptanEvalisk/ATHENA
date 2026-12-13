// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once
#include <QCheckBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QHBoxLayout>
#include <QSignalBlocker>
#include <QListWidget>
#include <QMap>
#include <QMessageBox>
#include <QStackedWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

class QTMMcpPermissions final: public QWidget {
  struct Row {
    QTreeWidgetItem* resource;
    QCheckBox* all;
    QListWidget* commands;
    QToolButton* add;
  };
  QTreeWidget* resources= new QTreeWidget;
  QStackedWidget* pages= new QStackedWidget;
  QList<Row> rows;

  static QString prompt (QWidget* parent, const QString& title, const QString& label) {
    const auto name= QInputDialog::getText (parent, title, label).trimmed ();
    if (name == "*" || name.simplified ().contains (' ')) {
      QMessageBox::warning (parent, title, "Enter a single name without spaces or a wildcard.");
      return {};
    }
    return name;
  }

  static QToolButton* addButton (const QString& label) {
    auto* button= new QToolButton;
    button->setIcon (QIcon::fromTheme ("list-add", QIcon::fromTheme ("add")));
    button->setText (label);
    button->setToolButtonStyle (Qt::ToolButtonTextBesideIcon);
    button->setAutoRaise (true);
    return button;
  }

  static QStringList selected (const Row& row) {
    if (row.all->isChecked ()) return {"*"};
    QStringList names;
    for (int i= 0; i < row.commands->count (); ++i) {
      auto* item= row.commands->item (i);
      if (item->checkState () == Qt::Checked) names << item->text ();
    }
    return names;
  }

  void refresh (const Row& row) {
    const bool enabled= row.resource->checkState (0) == Qt::Checked;
    row.all->setEnabled (enabled);
    row.commands->setEnabled (enabled && !row.all->isChecked ());
    row.add->setEnabled (enabled && !row.all->isChecked ());
    const auto names= selected (row);
    const QSignalBlocker block (resources);
    row.resource->setText (1, !enabled ? "Blocked" : row.all->isChecked () ? "All commands" :
      names.isEmpty () ? "Resolve only" : QString::number (names.size ()));
    row.resource->setToolTip (1, enabled ? names.join (", ") : QString ());
  }

  void addResource (const QString& type, QStringList choices, bool enabled, const QStringList& allowed) {
    auto* resource= new QTreeWidgetItem (resources, {type});
    resource->setCheckState (0, enabled ? Qt::Checked : Qt::Unchecked);
    auto* page= new QWidget;
    auto* layout= new QVBoxLayout (page);
    layout->setContentsMargins (0, 0, 0, 0);
    auto* all= new QCheckBox ("All commands (*)");
    all->setChecked (allowed.contains ("*"));
    auto* commands= new QListWidget;
    choices.append (allowed);
    choices.removeAll ("*");
    choices.removeDuplicates ();
    for (const auto& name: choices) {
      auto* item= new QListWidgetItem (name, commands);
      item->setCheckState (allowed.contains (name) ? Qt::Checked : Qt::Unchecked);
    }
    layout->addWidget (all);
    layout->addWidget (commands);
    auto* add= addButton ("Add command");
    layout->addWidget (add, 0, Qt::AlignLeft);
    connect (add, &QToolButton::clicked, commands, [commands] {
      const QString name= prompt (commands, "Add command", "Command name:");
      if (name.isEmpty ()) return;
      const auto matches= commands->findItems (name, Qt::MatchExactly);
      auto* item= matches.isEmpty () ? new QListWidgetItem (name, commands) : matches.first ();
      item->setCheckState (Qt::Checked);
      commands->setCurrentItem (item);
    });
    const Row row {resource, all, commands, add};
    rows << row;
    pages->addWidget (page);
    connect (commands, &QListWidget::itemChanged, this, [this, row] { refresh (row); });
    connect (all, &QCheckBox::toggled, this, [this, row] { refresh (row); });
    refresh (row);
  }

public:
  // Keep the existing profile encoding, including resolve-only rows and
  // commands supplied by responders that this version does not know about.
  static QMap<QString, QStringList> parse (const QString& text) {
    QMap<QString, QStringList> result;
    for (const auto& line: text.split ('\n', Qt::SkipEmptyParts)) {
      const auto words= line.simplified ().split (' ', Qt::SkipEmptyParts);
      if (!words.isEmpty ()) result[words.front ()]= words.mid (1);
    }
    return result;
  }

  explicit QTMMcpPermissions (const QString& text) {
    auto* layout= new QHBoxLayout (this);
    layout->setContentsMargins (0, 0, 0, 0);
    auto* left= new QVBoxLayout;
    resources->setRootIsDecorated (false);
    resources->setHeaderLabels ({"Resource type", "Commands"});
    resources->header ()->setSectionResizeMode (0, QHeaderView::ResizeToContents);
    left->addWidget (resources);
    auto* add= addButton ("Add resource type");
    left->addWidget (add, 0, Qt::AlignLeft);
    layout->addLayout (left, 1);
    layout->addWidget (pages, 1);
    setMinimumHeight (fontMetrics ().height () * 10);

    auto grants= parse (text);
    auto offer= [&](const QString& type, const QStringList& choices) {
      const bool enabled= grants.contains (type);
      addResource (type, choices, enabled, grants.take (type));
    };
    const QStringList read {"inspect", "get"};
    const QStringList node= read + QStringList {"get_latex", "get_html", "set", "insert",
      "insert_before", "insert_after", "erase", "set_tag", "clear_formatting",
      "update_properties", "assign_id"};
    offer ("root", read);
    offer ("buffer", read + QStringList {"context", "set_cursor", "insert_at_cursor"});
    offer ("slideshow", read + QStringList {"start", "rehearse", "next", "previous",
      "jump", "pause", "resume", "restart_slide", "end"});
    offer ("rehearsal", read + QStringList {"summary"});
    offer ("rehearsal-slide", read);
    offer ("rehearsal-visit", read);
    offer ("document", node + QStringList {"batch", "relocate_source_position"});
    offer ("node", node);
    offer ("vault", read + QStringList {"create_namespace", "propose_transformation", "transformation_status"});
    offer ("namespace", read + QStringList {"members", "relations", "template_fields", "sorter_source",
      "set", "delete", "rename", "set_relation", "remove_relation", "create_file", "subproduct"});
    offer ("directory", read + QStringList {"create_document"});
    offer ("file", read + QStringList {"check", "buffers", "open"});
    offer ("artifact", read);
    offer ("rag", {"inspect", "status", "search"});
    offer ("rag_chunk", read);
    for (auto it= grants.cbegin (); it != grants.cend (); ++it)
      addResource (it.key (), {}, true, it.value ());

    connect (resources, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
      if (item) pages->setCurrentIndex (resources->indexOfTopLevelItem (item));
    });
    connect (resources, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
      resources->setCurrentItem (item);
      refresh (rows.at (resources->indexOfTopLevelItem (item)));
    });
    connect (add, &QToolButton::clicked, this, [this] {
      const auto type= prompt (this, "Add resource type", "Resource type:");
      if (type.isEmpty ()) return;
      const auto matches= resources->findItems (type, Qt::MatchExactly);
      if (matches.isEmpty ()) {
        const QSignalBlocker block (resources);
        addResource (type, {"inspect", "get"}, true, {});
      }
      auto* item= matches.isEmpty () ? rows.last ().resource : matches.first ();
      item->setCheckState (0, Qt::Checked);
      resources->setCurrentItem (item);
    });
    resources->setCurrentItem (resources->findItems ("document", Qt::MatchExactly).first ());
  }

  QString encoded () const {
    QStringList lines;
    for (const auto& row: rows)
      if (row.resource->checkState (0) == Qt::Checked)
        lines << (QStringList {row.resource->text (0)} + selected (row)).join (' ');
    return lines.join ('\n');
  }
};
