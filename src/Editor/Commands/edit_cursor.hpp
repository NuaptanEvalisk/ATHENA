
/******************************************************************************
* MODULE     : cursor.hpp
* DESCRIPTION: for cursor handling in TeXmacs
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef EDIT_CURSOR_H
#define EDIT_CURSOR_H
#include "Editor/editor.hpp"

#define DIRECT 0
#define CENTER 1
#define HORIZONTAL 2
#define VERTICAL 3

class edit_cursor_rep: virtual public editor_rep {
protected:
  cursor cu;         // the cursor
  cursor mv;         // "ghost cursor" position when moving cursor
  int    mv_status;  // cursor status during movements
  bool searching_forwards= false;

protected:
  cursor& the_cursor () override;
  cursor& the_ghost_cursor () override;

  bool cursor_is_accessible () override;
  path make_cursor_accessible (path p, bool forwards) override;
  path make_cursor_accessible (path p, bool forwards, const cursor_navigation&);
  void go_horizontal (bool forwards);
  path tree_path (path sp, SI x, SI y, SI delta, bool source= false) override;
  path tree_path (path sp, SI x, SI y, SI delta,
                  athena::text::caret_affinity* affinity, path* box_path= nullptr,
                  bool source= false);
  std::optional<bool> cursor_move_sub (SI& x0, SI& y0, SI& delta, SI dx, SI dy);
  std::optional<bool> cursor_move (SI dx, SI dy);
  bool move_horizontal_physical (bool forwards);
  bool move_to_physical (SI x, SI y, bool absolute= true) override;
  void adjust_ghost_cursor (int status);
  void notify_cursor_moved (int status);

public:
  edit_cursor_rep ();
  ~edit_cursor_rep () override;

  /* visual cursor movement */
  void go_to (SI x, SI y, bool absolute= true) override;
  void go_left_physical () override;
  void go_right_physical () override;
  void go_left () override;
  void go_right () override;
  void go_up () override;
  void go_down () override;
  void go_start_line () override;
  void go_end_line () override;
  void go_page_up () override;
  void go_page_down () override;

  /* logical cursor movement */
  void adjust_cursor ();
  void go_to_here () override;
  void go_to (path p) override;
  void go_to_correct (path p) override;
  void go_to_start (path p) override;
  void go_to_end (path p) override;
  void go_to_border (path p, bool at_start) override;
  void go_start () override;
  void go_end () override;
  void go_start_paragraph () override;
  void go_end_paragraph () override;
  void go_start_of (tree_label what) override;
  void go_end_of (tree_label what) override;
  void go_start_with (string var, string val) override;
  void go_end_with (string var, string val) override;

  /* other cursor routines */
  path search_label (string s, bool local) override;
  void go_to_label (string s) override;
  tree get_labels () override;
};

#endif // defined EDIT_CURSOR_H
