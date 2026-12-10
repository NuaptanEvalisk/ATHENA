/******************************************************************************
* MODULE     : QTMCommandPalette.cpp
* DESCRIPTION: Qt command palette backed by the native command registry
* COPYRIGHT  : (C) 2026 Felix
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "UI/Qt/Commands/QTMCommandPalette.hpp"
#include "UI/Qt/Shell/QTMApplication.hpp"
#include "UI/Qt/Commands/QTMCommandRegistry.hpp"
#include "UI/Qt/Shell/QTMMainTabWindow.hpp"

#ifdef USE_KF6
#include <KCommandBar>
#endif

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QHash>
#include <QIcon>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QString>
#include <QVariant>
#include <QVBoxLayout>
#include <QVector>

namespace {

struct PaletteGroup {
  QString name;
  QList<QAction*> actions;
};

QAction*
make_palette_action (QObject* parent, const QTMCommandDefinition& definition,
                     const QTMCommandContext& context) {
  QTMCommandRegistry& registry= QTMCommandRegistry::instance ();
  QTMCommandState state= registry.state (definition.id, context);
  QIcon icon= tmapp ()->icon_manager ().getPresentationIcon (definition.icon);
  QAction* action= new QAction (icon, definition.label, parent);
  action->setEnabled (state.available && state.enabled);
  action->setCheckable (state.checkable);
  action->setChecked (state.checkable && state.checked);
  action->setShortcut (definition.shortcut);
  QString path= definition.category + " -> " + definition.label;
  action->setToolTip (path);
  action->setStatusTip (definition.help.isEmpty () ? path: definition.help);
  action->setWhatsThis (definition.help);

  QString id= definition.id;
  QObject::connect (action, &QAction::triggered, action,
                    [id, context] () {
    (void) QTMCommandRegistry::instance ().execute (id, context);
  });
  return action;
}

QVector<PaletteGroup>
build_palette_groups (QObject* parent, const QTMCommandContext& context) {
  QVector<PaletteGroup> groups;
  QHash<QString, int> groupIndex;
  const QVector<QTMCommandDefinition>& commands=
    QTMCommandRegistry::instance ().commands ();
  for (const QTMCommandDefinition& definition: commands) {
    if (!definition.showInPalette) continue;
    int index= groupIndex.value (definition.category, -1);
    if (index < 0) {
      index= groups.size ();
      PaletteGroup group;
      group.name= definition.category;
      groups.append (std::move (group));
      groupIndex.insert (definition.category, index);
    }
    groups[index].actions.append (
      make_palette_action (parent, definition, context));
  }
  QTMCommandRegistry& registry= QTMCommandRegistry::instance ();
  std::function<void(const QVector<QTMCommandMenuItem>&, const QString&)> appendProviders;
  appendProviders= [&] (const QVector<QTMCommandMenuItem>& items, const QString& path) {
    for (const auto& item: items) {
      if (item.kind == QTMCommandMenuItem::Kind::Submenu) {
        appendProviders (item.items, path + " -> " + item.label);
        continue;
      }
      if (item.kind != QTMCommandMenuItem::Kind::Provider || !item.showInPalette)
        continue;
      PaletteGroup group;
      group.name= path.section (" -> ", 0, 0);
      const QString prefix= path.section (" -> ", 1);
      for (const auto& entry: registry.providerItems (item.providerId, context)) {
        if (!entry.state.available) continue;
        const QString entryPrefix= item.providerId == QStringLiteral ("document-menu")
          ? entry.group : QString ();
        const QString label= entryPrefix.isEmpty () ? entry.label :
          entryPrefix + QStringLiteral (" -> ") + entry.label;
        QAction* action= new QAction (
          tmapp ()->icon_manager ().getPresentationIcon (entry.icon),
          prefix.isEmpty () ? label : prefix + " -> " + label, parent);
        action->setEnabled (entry.state.enabled);
        action->setCheckable (entry.state.checkable);
        action->setChecked (entry.state.checkable && entry.state.checked);
        action->setToolTip (path + " -> " + label);
        action->setStatusTip (entry.help);
        QObject::connect (action, &QAction::triggered, action,
                          [provider= item.providerId, key= entry.key, context] () {
          (void) QTMCommandRegistry::instance ().executeProviderItem (
            provider, key, context);
        });
        group.actions.append (action);
      }
      if (!group.actions.isEmpty ()) groups.append (std::move (group));
    }
  };
  for (const auto& menu: registry.menus ())
    appendProviders (menu.items, menu.label);
  return groups;
}

#ifndef USE_KF6
QAction*
action_for_item (QListWidgetItem* item) {
  if (item == nullptr) return nullptr;
  quintptr ptr= item->data (Qt::UserRole).value<quintptr> ();
  return reinterpret_cast<QAction*> (ptr);
}

void
select_first_visible (QListWidget* list) {
  if (list == nullptr) return;
  for (int i= 0; i < list->count (); ++i) {
    QListWidgetItem* item= list->item (i);
    if (item != nullptr && !item->isHidden () &&
        (item->flags () & Qt::ItemIsEnabled)) {
      list->setCurrentItem (item);
      return;
    }
  }
  list->setCurrentItem (nullptr);
}

void
show_qt_command_palette (QWidget* host,
                         const QTMCommandContext& context) {
  QDialog* palette= new QDialog (host);
  palette->setAttribute (Qt::WA_DeleteOnClose);
  palette->setWindowTitle (QObject::tr ("Command palette"));

  QVBoxLayout* layout= new QVBoxLayout (palette);
  QLineEdit* filter= new QLineEdit (palette);
  QListWidget* list= new QListWidget (palette);
  filter->setPlaceholderText (QObject::tr ("Search commands"));
  list->setSelectionMode (QAbstractItemView::SingleSelection);
  layout->addWidget (filter);
  layout->addWidget (list);

  QVector<PaletteGroup> groups= build_palette_groups (palette, context);
  for (const PaletteGroup& group: groups)
    for (QAction* action: group.actions) {
      QListWidgetItem* item=
        new QListWidgetItem (action->icon (), action->text (), list);
      QString tooltip= group.name + " -> " + action->text ();
      if (!action->statusTip ().isEmpty ())
        tooltip += "\n" + action->statusTip ();
      item->setToolTip (tooltip);
      item->setData (Qt::UserRole,
                     QVariant::fromValue<quintptr> (
                       reinterpret_cast<quintptr> (action)));
      if (!action->isEnabled ())
        item->setFlags (item->flags () & ~Qt::ItemIsEnabled);
    }

  QObject::connect (filter, &QLineEdit::textChanged, list,
                    [list] (const QString& text) {
    for (int i= 0; i < list->count (); ++i) {
      QListWidgetItem* item= list->item (i);
      if (item == nullptr) continue;
      bool matched= text.isEmpty () ||
        item->text ().contains (text, Qt::CaseInsensitive) ||
        item->toolTip ().contains (text, Qt::CaseInsensitive);
      item->setHidden (!matched);
    }
    select_first_visible (list);
  });

  auto trigger_current= [palette, list] () {
    QAction* action= action_for_item (list->currentItem ());
    if (action != nullptr && action->isEnabled ()) {
      action->trigger ();
      palette->close ();
    }
  };
  QObject::connect (list, &QListWidget::itemActivated, palette,
                    [palette] (QListWidgetItem* item) {
    QAction* action= action_for_item (item);
    if (action != nullptr && action->isEnabled ()) {
      action->trigger ();
      palette->close ();
    }
  });
  QObject::connect (filter, &QLineEdit::returnPressed,
                    palette, trigger_current);

  select_first_visible (list);
  palette->resize (640, 480);
  palette->show ();
  filter->setFocus ();
}
#endif

} // namespace

void
command_palette_show () {
  QTMMainTabWindow* shell= QTMMainTabWindow::topTabWindow ();
  if (shell == nullptr) return;
  QWidget* host= QApplication::activeWindow ();
  if (host == nullptr) host= shell;
  show_command_palette_for (QTMCommandRegistry::instance ().captureContext (
    shell, QApplication::focusWidget (), host));
}

void
show_command_palette_for (const QTMCommandContext& context) {
  if (!context.shell || !QTMCommandRegistry::instance ().initialize ()) return;
  QWidget* host= context.workPane ? context.workPane->window () : context.shell.data ();
#ifdef USE_KF6
  KCommandBar* palette= new KCommandBar (host);
  palette->setAttribute (Qt::WA_DeleteOnClose);
  QVector<PaletteGroup> source= build_palette_groups (palette, context);
  QVector<KCommandBar::ActionGroup> groups;
  for (const PaletteGroup& sourceGroup: source) {
    KCommandBar::ActionGroup group;
    group.name= sourceGroup.name;
    group.actions= sourceGroup.actions;
    groups.append (std::move (group));
  }
  palette->setActions (groups);
  palette->show ();
#else
  show_qt_command_palette (host, context);
#endif
}
