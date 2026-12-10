/******************************************************************************
* MODULE     : QTMCommandPalette.hpp
* DESCRIPTION: Qt command palette backed by the native command registry
* COPYRIGHT  : (C) 2026 Felix
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef QTMCOMMANDPALETTE_HPP
#define QTMCOMMANDPALETTE_HPP

void command_palette_show ();
struct QTMCommandContext;
void show_command_palette_for (const QTMCommandContext& context);

#endif // QTMCOMMANDPALETTE_HPP
