
/******************************************************************************
* MODULE     : edit_mouse.cpp
* DESCRIPTION: Mouse handling
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Editor/Commands/edit_interface.hpp"
#include "Document/Model/slide_outline.hpp"
#include "boot.hpp"
#include "Editor/Commands/native_input_events.hpp"
#include "Editor/Commands/structured_commands.hpp"
#include "Editor/Commands/format_geometry.hpp"
#include "Editor/Commands/selection_autoscroll.hpp"
#include "Editor/Commands/table_resize.hpp"
#include "App/Runtime/actor_ui_bridge.hpp"
#include "App/Runtime/tm_buffer.hpp"
#include "tm_timer.hpp"
#include "link.hpp"
#include "Editor/Commands/link_markup.hpp"
#include "Domains/Vault/vault_image_insertion.hpp"
#include "analyze.hpp"
#include "message.hpp"
#include "tree_select.hpp"
#include "window.hpp"
#include "vault.hpp"
#include "Typesetting/Env/local_environment.hpp"

  // These are tm-defined in graphics-utils.scm (looks like they shouldn't)
#define ShiftMask     256
#define LockMask      512
#define ControlMask  1024
#define Mod1Mask     2048
#define Mod2Mask     4096
#define Mod3Mask     8192
#define Mod4Mask    16384
#define Mod5Mask    32768

void disable_double_clicks ();

static bool
unix_primary_selection_disabled () {
  return get_preference ("disable unix primary selection", "off") == "on";
}

static SI
selection_hit_x (box eb, SI x) {
  return selection_hit_test_x (x, eb->x1, eb->x2);
}

static const int IMAGE_RESIZE_NONE   = 0;
struct image_grip { int x, y; const char* cursor; };
static constexpr image_grip image_grips[]= {
  {0,0,nullptr},
  {-1,1,"XC_bottom_right_corner"}, {1,-1,"XC_bottom_right_corner"},
  {1,1,"XC_bottom_left_corner"}, {-1,-1,"XC_bottom_left_corner"},
  {-1,0,"XC_right_side"}, {1,0,"XC_right_side"},
  {0,1,"XC_bottom_side"}, {0,-1,"XC_bottom_side"}
};

static rectangle
grip_bounds (rectangle r, image_grip g, SI radius) {
  SI x= g.x < 0 ? r->x1 : g.x > 0 ? r->x2 : (r->x1+r->x2)/2;
  SI y= g.y < 0 ? r->y1 : g.y > 0 ? r->y2 : (r->y1+r->y2)/2;
  return rectangle (x-radius, y-radius, x+radius, y+radius);
}
static const int TABLE_RESIZE_NONE   = 0;
static const int TABLE_RESIZE_COLUMN = 1;
static const int TABLE_RESIZE_ROW    = 2;

/******************************************************************************
* Routines for the mouse
******************************************************************************/

static bool
is_image_tree (tree t) {
  return is_func (t, IMAGE, 5);
}

static bool
inside_rect (SI x, SI y, rectangle r) {
  return x >= r->x1 && x <= r->x2 && y >= r->y1 && y <= r->y2;
}

static SI
abs_si (SI x) {
  return x >= 0? x: -x;
}

static void
extend_with_candidate (array<path>& ps, path p) {
  while (!is_nil (p)) {
    ps << p;
    p= path_up (p);
  }
}

bool
edit_interface_rep::selected_image_path (path& p) {
  array<path> ps;
  path p1, p2;
  get_selection (p1, p2);
  extend_with_candidate (ps, p1);
  extend_with_candidate (ps, p2);
  extend_with_candidate (ps, tp);

  for (int i=0; i<N(ps); i++) {
    path q= ps[i];
    if (rp <= q && has_subtree (et, q) && is_image_tree (subtree (et, q))) {
      p= q;
      return true;
    }
  }
  return false;
}

bool
edit_interface_rep::image_bounds (path p, rectangle& r) {
  if (!(rp <= p) || !has_subtree (et, p) || !is_image_tree (subtree (et, p)))
    return false;
  selection sel= eb->find_check_selection (p * 0, p * 1);
  if (!sel->valid || is_nil (sel->rs)) return false;
  r= least_upper_bound (sel->rs);
  return r != rectangle (0, 0, 0, 0);
}

rectangles
edit_interface_rep::image_resize_handles (rectangle r) {
  rectangles result;
  for (auto g: image_grips)
    if (g.cursor) result= rectangles (grip_bounds (r, g, 5*pixel), result);
  return result;
}

int
edit_interface_rep::image_resize_handle_at (SI x, SI y,
                                            rectangle& r, path& p) {
  if (!selected_image_path (p) || !image_bounds (p, r)) return IMAGE_RESIZE_NONE;

  for (int i=1; i<int (sizeof (image_grips)/sizeof (*image_grips)); ++i)
    if (inside_rect (x, y, grip_bounds (r, image_grips[i], 7*pixel))) return i;
  return IMAGE_RESIZE_NONE;
}

bool
edit_interface_rep::image_resize_start (SI x, SI y) {
  if (image_resize_active) return true;
  if (inside_graphics ()) return false;
  rectangle r;
  path p;
  int handle= image_resize_handle_at (x, y, r, p);
  if (handle == IMAGE_RESIZE_NONE) return false;

  const path source= reverse (p);
  auto find_image= [&] (auto&& self, box b, SI ox, SI oy) -> box {
    if (b->ip == source &&
        get_image_box_picture (b, image_resize_picture, image_resize_alpha)) {
      // Selection rectangles may be clipped; the raster describes the full box.
      r= rectangle (ox+b->x1, oy+b->y1, ox+b->x2, oy+b->y2);
      return b;
    }
    for (int i=0; i<N(b); ++i) {
      box found= self (self, b[i], ox+b->sx(i), oy+b->sy(i));
      if (!is_nil (found)) return found;
    }
    return box ();
  };
  image_resize_box= find_image (find_image, eb, 0, 0);
  if (is_nil (image_resize_box)) return false;

  image_resize_active= true;
  if (ui_endpoint) ui_endpoint->set_image_resize_active (true);
  image_resize_handle= handle;
  image_resize_path  = p;
  image_resize_start_x= x;
  image_resize_start_y= y;
  image_resize_x1= r->x1; image_resize_y1= r->y1;
  image_resize_x2= r->x2; image_resize_y2= r->y2;
  image_resize_width= r->x2 - r->x1;
  image_resize_height= r->y2 - r->y1;
  image_resize_value= "";
  image_resize_rects= image_resize_handles (r);
  (void) publish_ui (actor_command_kind::ui_mouse_grab, 1);
  return true;
}

bool
edit_interface_rep::image_resize_update (SI x, SI y) {
  if (!image_resize_active) return false;
  path p= image_resize_path;
  if (!(rp <= p) || !has_subtree (et, p) || !is_image_tree (subtree (et, p))) {
    image_resize_finish ();
    return true;
  }

  SI min_w= max (as_length ("8px"), (SI) 1);
  SI max_w= max (as_length ("4096px"), min_w);
  SI old_w= max (abs_si (image_resize_x2 - image_resize_x1), (SI) 1);
  SI old_h= max (abs_si (image_resize_y2 - image_resize_y1), (SI) 1);
  auto g= image_grips[image_resize_handle];
  double sx= 1.0 + double (g.x * (x-image_resize_start_x)) / old_w;
  double sy= 1.0 + double (g.y * (y-image_resize_start_y)) / old_h;
  double scale= !g.x ? sy : !g.y ? sx :
    (sx >= 1.0 && sy >= 1.0)? min (sx, sy): max (sx, sy);

  SI final_w= (SI) tm_round (((double) old_w) * scale);
  final_w= min (max (final_w, min_w), max_w);
  SI px_len= (SI) tm_round (((double) max (as_length ("1px"), (SI) 1)) *
                            zoomf);
  px_len= max (px_len, (SI) 1);
  int width_px= (int) max ((SI) 1, (SI) tm_round (((double) final_w) /
                                                   ((double) px_len)));
  string width= as_string (width_px) * "px";
  if (image_resize_value == width ||
      (image_resize_value == "" && x == image_resize_start_x &&
       y == image_resize_start_y)) return true;

  invalidate (thicken (rectangle (image_resize_x1,
    image_resize_y2 - image_resize_height,
    image_resize_x1 + image_resize_width, image_resize_y2), 8*pixel, 8*pixel));
  image_resize_value= width;
  image_resize_width= width_px * px_len;
  image_resize_height= (SI) tm_round (double (old_h) * image_resize_width / old_w);
  rectangle r (image_resize_x1, image_resize_y2 - image_resize_height,
               image_resize_x1 + image_resize_width, image_resize_y2);
  invalidate (thicken (r, 8*pixel, 8*pixel));
  image_resize_rects= image_resize_handles (r);
  if (!is_nil (image_resize_rects)) invalidate (image_resize_rects);
  notify_change (THE_DECORATIONS);
  return true;
}

void
edit_interface_rep::image_resize_finish (bool commit) {
  if (!image_resize_active) return;
  invalidate (thicken (rectangle (image_resize_x1,
    image_resize_y2 - max (image_resize_height, image_resize_y2-image_resize_y1),
    image_resize_x1 + max (image_resize_width, image_resize_x2-image_resize_x1),
    image_resize_y2), 8*pixel, 8*pixel));
  image_resize_active= false;
  if (ui_endpoint) ui_endpoint->set_image_resize_active (false);
  path p= image_resize_path;
  if (commit && image_resize_value != "" && rp <= p &&
      has_subtree (et, p) && is_image_tree (subtree (et, p))) {
    const auto context= editor_rep::cursor_context_at (p * 0);
    string height;
    if (context && subtree (et, p)[2] != "") {
      const double px_len= max (double (as_length ("1px")) * zoomf, 1.0);
      height= as_string (max (1, (int) tm_round (
        image_resize_height / px_len))) * "px";
    }
    // Keep the image entry across the edit, which invalidates live contexts.
    if (context) with_selection_context ([&] {
      if (subtree (et, p)[1] != image_resize_value)
        assign (p * 1, image_resize_value);
      if (height != "" && subtree (et, p)[2] != height)
        assign (p * 2, height);
      set_selection (p * 0, p * 1);
    }, context);
  }
  image_resize_box= box ();
  image_resize_picture= picture ();
  image_resize_value= "";
  image_resize_handle= IMAGE_RESIZE_NONE;
  if (!is_nil (image_resize_rects)) invalidate (image_resize_rects);
  image_resize_rects= rectangles ();
  (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
  notify_change (THE_DECORATIONS);
}

bool
edit_interface_rep::table_cell_bounds (path fp, int row, int column,
                                       rectangle& r) {
  if (!(rp <= fp) || !has_subtree (et, fp)) return false;
  tree format= subtree (et, fp);
  if (!is_func (format, TFORMAT) && !is_func (format, TABLE)) return false;
  int rows, columns;
  table_get_extents (fp, rows, columns);
  if (row < 0 || row >= rows || column < 0 || column >= columns) return false;
  path cp= fp * ::table_search_cell (format, row, column);
  selection sel= eb->find_check_selection (cp * 0, cp * 1);
  if (is_nil (sel->rs)) return false;
  r= least_upper_bound (sel->rs);
  return r != rectangle (0, 0, 0, 0);
}

int
edit_interface_rep::table_resize_handle_at (SI x, SI y, path& best_fp,
                                            int& best_row, int& best_column,
                                            rectangle& best_rect) {
  if (inside_graphics ()) return TABLE_RESIZE_NONE;
  SI threshold= 6 * pixel;
  SI probe_x[5]= {x, x - threshold, x + threshold, x, x};
  SI probe_y[5]= {y, y, y, y - threshold, y + threshold};
  SI best_distance= threshold + 1;
  int best_handle= TABLE_RESIZE_NONE;

  for (int probe=0; probe<5; probe++) {
    path hit= tree_path (path (), probe_x[probe], probe_y[probe], 0);
    if (is_nil (hit) || !(rp <= hit)) continue;
    path structural= path_up (hit);
    if (!(rp <= structural) || !has_subtree (et, structural)) continue;
    path fp= ::table_search_format (et, structural);
    if (is_nil (fp) || !(rp <= fp) || !has_subtree (et, fp)) continue;
    if (!table_mouse_resize_allowed (et, fp)) continue;
    tree format= subtree (et, fp);
    if (!is_func (format, TFORMAT) && !is_func (format, TABLE)) continue;

    int row, column, rows, columns;
    ::table_search_coordinates (format, tail (structural, N(fp)), row, column);
    table_get_extents (fp, rows, columns);
    if (row < 0 || row >= rows || column < 0 || column >= columns) continue;

    rectangle cell;
    if (!table_cell_bounds (fp, row, column, cell)) continue;
    auto consider= [&] (int handle, int target_row, int target_column,
                         rectangle target, SI distance) {
      if (distance > threshold || distance >= best_distance) return;
      best_distance= distance;
      best_handle= handle;
      best_fp= fp;
      best_row= target_row;
      best_column= target_column;
      best_rect= target;
    };

    if (y >= cell->y1 - threshold && y <= cell->y2 + threshold) {
      consider (TABLE_RESIZE_COLUMN, row, column, cell,
                abs_si (x - cell->x2));
      if (column > 0) {
        rectangle previous;
        if (table_cell_bounds (fp, row, column - 1, previous))
          consider (TABLE_RESIZE_COLUMN, row, column - 1, previous,
                    abs_si (x - cell->x1));
      }
    }
    if (x >= cell->x1 - threshold && x <= cell->x2 + threshold) {
      consider (TABLE_RESIZE_ROW, row, column, cell,
                abs_si (y - cell->y1));
      if (row > 0) {
        rectangle previous;
        if (table_cell_bounds (fp, row - 1, column, previous))
          consider (TABLE_RESIZE_ROW, row - 1, column, previous,
                    abs_si (y - cell->y2));
      }
    }
  }
  return best_handle;
}

bool
edit_interface_rep::table_resize_start (SI x, SI y) {
  if (table_resize_active) return true;
  path fp;
  int row= 0, column= 0;
  rectangle r;
  int handle= table_resize_handle_at (x, y, fp, row, column, r);
  if (handle == TABLE_RESIZE_NONE) return false;

  if (is_func (subtree (et, fp), TABLE)) insert_node (fp * 0, TFORMAT);
  table_resize_active= true;
  hanging_reanchor_pending= false;
  notify_change (THE_FREEZE);
  if (ui_endpoint) ui_endpoint->set_table_resize_active (true);
  table_resize_value= "";
  table_resize_handle= handle;
  table_resize_format_path= fp;
  table_resize_row= row;
  table_resize_column= column;
  table_resize_start_x= x;
  table_resize_start_y= y;
  table_resize_initial_size= handle == TABLE_RESIZE_COLUMN ?
    abs_si (r->x2 - r->x1) : abs_si (r->y2 - r->y1);
  (void) publish_ui (actor_command_kind::ui_mouse_grab, 1);
  return true;
}

bool
edit_interface_rep::table_resize_update (SI x, SI y) {
  if (!table_resize_active) return false;
  // Resizing targets the pointer, not the text cursor. Following a cursor
  // outside the table changes the next motion's document coordinates.
  notify_change (THE_FREEZE);
  path fp= table_resize_format_path;
  if (!(rp <= fp) || !has_subtree (et, fp) ||
      !table_mouse_resize_allowed (et, fp) ||
      (!is_func (subtree (et, fp), TFORMAT) &&
       !is_func (subtree (et, fp), TABLE))) {
    table_resize_finish ();
    return true;
  }

  SI delta= table_resize_handle == TABLE_RESIZE_COLUMN ?
    x - table_resize_start_x : table_resize_start_y - y;
  SI min_size= max (as_length ("16px"), (SI) 1);
  SI final_size= max (table_resize_initial_size + delta, min_size);
  // Convert typesetter coordinates to a physical unit, without applying zoom
  // again. The persisted size must also scale with the PDF renderer's DPI.
  string length= as_string (double (final_size) / as_length ("1bp")) * "bp";
  if (length == table_resize_value ||
      (table_resize_value == "" && delta == 0)) return true;
  bool first= table_resize_value == "";
  table_resize_value= length;
  tree value (length);

  if (table_resize_handle == TABLE_RESIZE_COLUMN) {
    table_set_format (fp, 1, table_resize_column + 1, -1,
                      table_resize_column + 1, CELL_WIDTH, value);
    if (first)
      table_set_format (fp, 1, table_resize_column + 1, -1,
                        table_resize_column + 1, CELL_HMODE, tree ("exact"));
  }
  else {
    table_set_format (fp, table_resize_row + 1, 1,
                      table_resize_row + 1, -1, CELL_HEIGHT, value);
    if (first)
      table_set_format (fp, table_resize_row + 1, 1,
                        table_resize_row + 1, -1, CELL_VMODE, tree ("exact"));
  }

  // The format edits already notify their owning bridge. Do not invalidate
  // the entire document and its environment on every pointer sample.
  return true;
}

void
edit_interface_rep::table_resize_finish () {
  if (!table_resize_active) return;
  table_resize_active= false;
  hanging_reanchor_pending= false;
  // The final size may still need layout after the drag flag is cleared.
  notify_change (THE_FREEZE);
  if (ui_endpoint) ui_endpoint->set_table_resize_active (false);
  table_resize_value= "";
  table_resize_handle= TABLE_RESIZE_NONE;
  table_resize_format_path= path ();
  (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
}

bool
edit_interface_rep::mouse_message (string message, SI x, SI y) {
  rectangles rs;
  tree r= eb->message (message, x, y, rs);
  if (N(rs) != 0) invalidate (rs);
  if (is_func (r, TUPLE, 5) && r[0] == "commutative-diagram-event" &&
      is_atomic (r[1]) && is_atomic (r[2]) && is_atomic (r[3]) &&
      is_atomic (r[4]) &&
      is_double (r[2]->label) && is_double (r[3]->label))
    return commutative_diagram_pointer_event (
      r[1]->label, as_double (r[2]->label), as_double (r[3]->label),
      as_path (r[4]->label));
  if (is_tuple (r, "direct-link", 1) && is_atomic (r[1])) {
    native_link_go_to_url (r[1]->label);
    return true;
  }
  return r != "";
}

color
edit_interface_rep::mouse_clickable_color () {
  path sp= find_innermost_scroll (eb, tp);
  path bp= find_scrolled_box_path (eb, sp, last_x, last_y, 0);
  path p= eb->find_tree_path (bp);
  const auto context= display_context_at (p, bp);
  tree t= context ? context->effective_value (CLICKABLE_COLOR) : get_init_value (CLICKABLE_COLOR);
  if (!is_atomic (t)) t= "#20A060";
  return named_color (t->label);
}

void
edit_interface_rep::mouse_click (SI x, SI y) {
  if (mouse_message ("click", x, y)) return;
  start_x= x;
  start_y= y;
  (void) publish_ui (actor_command_kind::ui_mouse_grab, 1);
}

bool
edit_interface_rep::mouse_extra_click (SI x, SI y) {
  if (!move_to_physical (x, y)) return false;
  if (mouse_message ("double-click", x, y)) return true;
  if (!is_nil (mouse_ids)) {
    native_link_follow_ids (mouse_ids, "double-click");
    return true;
  }
  if (!move_to_physical (x, y)) return false;
  path p1, p2;
  get_selection (p1, p2);
  if ((p1==p2) || path_less (tp, p1) || path_less (p2, tp)) select (tp, tp);
  select_enlarge ();
  if (selection_active_any ())
    if (!unix_primary_selection_disabled ())
      selection_set ("mouse", selection_get (), true);
  return false;
}

void
edit_interface_rep::mouse_adjust_selection (SI x, SI y, int mods) {
  if (inside_graphics () || mods <=1) return;
  if (mouse_message ("drag", x, y)) return;
  SI hit_x= selection_hit_x (eb, x);
  if (!move_to_physical (hit_x, y)) return;
  end_x= x;
  end_y= y;
  path sp= find_innermost_scroll (eb, tp);
  path p1= tree_path (sp, selection_hit_x (eb, start_x), start_y, 0);
  path p2= tree_path (sp, selection_hit_x (eb, end_x), end_y, 0);
  path p3= tree_path (sp, hit_x, y, 0);
  if (is_nil (p1) || is_nil (p2) || is_nil (p3)) return;
  
  bool p1_p2= path_inf (p1, p2);
  bool p1_p3= path_inf (p1, p3);
  bool p2_p3= path_inf (p2, p3);
  
  if (mods & ShiftMask) { // Holding shift: enlarge in direction start_ -> end_
    if (!p1_p2 && p1_p3) { // p2<p1<p3
      start_x= end_x;
      start_y= end_y;
      end_x  = x;
      end_y  = y;
      p1     = p2;
      p2     = p3;
    } else if (!p1_p3 && p1_p2) {  // p3<p1<p2
      start_x= end_x;
      start_y= end_y;
      end_x  = x;
      end_y  = y;
      p1     = p3;
    } else if ((p2_p3 && !p1_p3) || (!p1_p2 && !p2_p3)) {  // p2<p3<p1, p3<p2<p1
      end_x= x;
      end_y= y;
      p2   = p1;
      p1   = p3;
    } else if ((p1_p2 && p2_p3) || (p1_p3 && !p2_p3)) {  // p1<p2<p3, p1<p3<p2
      end_x= x;
      end_y= y;
      p2   = p3;
    }
    selection_visible ();
    set_selection (p1, p2);
    notify_change (THE_SELECTION);
    if (!unix_primary_selection_disabled ())
      selection_set ("mouse", selection_get (), true);
  }
}

void
edit_interface_rep::mouse_drag (SI x, SI y) {
  if (inside_graphics ()) return;
  if (mouse_message ("drag", x, y)) return;
  if (!move_to_physical (selection_hit_x (eb, x), y)) return;
  end_x  = x;
  end_y  = y;
  selection_visible ();
  path sp= find_innermost_scroll (eb, tp);
  path p1= tree_path (sp, selection_hit_x (eb, start_x), start_y, 0);
  path p2= tree_path (sp, selection_hit_x (eb, end_x), end_y, 0);
  if (is_nil (p1) || is_nil (p2)) return;
  if (path_inf (p2, p1)) {
    path temp= p1;
    p1= p2;
    p2= temp;
  }
  set_selection (p1, p2);
  notify_change (THE_SELECTION);
}

void
edit_interface_rep::mouse_select (SI x, SI y, int mods, bool drag) {
  if (mouse_message ("select" , x, y)) return;
  if (!is_nil (mouse_ids) && (mods & (ShiftMask+Mod2Mask)) == 0 && !drag) {
    if (!native_link_has_cardlink (mouse_ids)) {
      native_link_follow_ids (mouse_ids, "click");
      disable_double_clicks ();
      return;
    }
  }
  bool b0= inside_graphics (false);
  SI hit_x= selection_hit_x (eb, x);
  if (!move_to_physical (hit_x, y)) return;
  if ((!b0 && inside_graphics (false)) || (b0 && !inside_graphics (false)))
    drag= false;
  if (!drag) {
    path sp= find_innermost_scroll (eb, tp);
    path p0= tree_path (sp, hit_x, y, 0);
    if (is_nil (p0)) return;
    set_selection (p0, p0);
    notify_change (THE_SELECTION);
  }
  if (selection_active_any ())
    if (!unix_primary_selection_disabled ())
      selection_set ("mouse", selection_get (), true);
}

void
edit_interface_rep::mouse_paste (SI x, SI y) { (void) x; (void) y;
  if (unix_primary_selection_disabled ()) return;
  if (mouse_message ("paste", x, y)) return;
  if (!move_to_physical (x, y)) return;
  selection_paste ("mouse");
}

void
edit_interface_rep::mouse_adjust (SI x, SI y, int mods) {
  if (mouse_message ("adjust", x, y)) return;
  publish_context_menu (x, y, mods, popup_menu_state_snapshot ());
}

void
edit_interface_rep::publish_context_menu (
  SI x, SI y, int mods, actor_popup_menu_snapshot popup) {
  if (get_init_string (PAGE_MEDIUM) == "slideshow") {
    const path target= tree_path (path (), x, y, 0);
    const athena::slides::deck_structure deck (the_buffer ());
    for (size_t i=0; i<deck.rows.size (); ++i) {
      if (deck.rows[i].level && (the_buffer_path () * deck.rows[i].where) <= target) {
        popup.slide_division_row= int (i);
        break;
      }
    }
  }
  rectangles ignored;
  tree hit= eb->message ("link-target", x, y, ignored);
  if (is_tuple (hit, "link-target", 1) && is_atomic (hit[1])) {
    const string prefix= "tmfs://artifact-disambiguation/";
    string target= hit[1]->label;
    auto vault= vault_capture_context ();
    if (vault && starts (target, prefix)) {
      string key= target (N(prefix), N(target));
      popup.artifact_name_key.assign (key.data (), N(key));
      popup.vault_incarnation= vault->incarnation;
    }
  }
  x= (SI) (x * magf);
  y= (SI) (y * magf);
  abs_round (x, y);
  if (!popup_open) {
    const auto request= popup.touch_request;
    if (ui_endpoint != nullptr)
      ui_endpoint->update_popup_menu_state (std::move (popup));
    const bool alternative= (mods & (ShiftMask + ControlMask)) != 0;
    popup_open= publish_ui (
      actor_command_kind::ui_show_popup,
      static_cast<std::uint64_t> (x), static_cast<std::uint64_t> (y),
      alternative ? 1U : 0U, request);
  }
}

void
edit_interface_rep::mouse_scroll (SI x, SI y, bool up) {
  string message= up? string ("scroll up"): string ("scroll down");
  if (mouse_message (message, x, y)) return;
  SI dy= 100*PIXEL;
  if (!up) dy= -dy;
  path sp= find_innermost_scroll (eb, tp);
  if (is_nil (sp)) {
    actor_viewport_snapshot viewport= ui_viewport ();
    x= viewport.scroll_x;
    y= viewport.scroll_y;
    y += dy;
    (void) publish_ui (
      actor_command_kind::ui_scroll_to,
      static_cast<std::uint64_t> (x), static_cast<std::uint64_t> (y));
  }
  else {
    SI x, y, sx, sy;
    rectangle outer, inner;
    find_canvas_info (eb, sp, x, y, sx, sy, outer, inner);
    SI ty= inner->y2 - inner->y1;
    SI cy= outer->y2 - outer->y1;
    if (ty > cy) {
      tree   old_yt= eb[path_up (sp)]->get_info ("scroll-y");
      string old_ys= as_string (old_yt);
      double old_p = 0.0;
      if (ends (old_ys, "%")) old_p= as_double (old_ys (0, N(old_ys)-1));
      double new_p= old_p + 100.0 * ((double) dy) / ((double) (ty - cy));
      new_p= max (min (new_p, 100.0), 0.0);
      tree new_yt= as_string (new_p) * "%";
      if (new_yt != old_yt && is_accessible (obtain_ip (old_yt))) {
        native_deferred_tree_set (old_yt, new_yt);
        temp_invalid_cursor= true;
      }
    }
  }
}

/******************************************************************************
* getting the cursor (both for text and graphics)
******************************************************************************/

cursor
edit_interface_rep::get_cursor () {
  if (inside_graphics ()) {
    frame f= find_frame ();
    if (!is_nil (f)) {
      point p= f [point (last_x, last_y)];
      p= f (p);
      SI x= (SI) p[0];
      SI y= (SI) p[1];
      return cursor (x, y, 0, -5*pixel, 5*pixel, 1.0);
    }
  }
  return copy (the_cursor ());
}

array<SI>
edit_interface_rep::get_mouse_position () {
  rectangle wr= get_window_extents ();
  SI sz= get_pixel_size ();
  double sf= ((double) sz) / 256.0;
  SI mx= ((SI) (last_x / sf)) + wr->x1;
  SI my= ((SI) (last_y / sf)) + wr->y2;
  return array<SI> (mx, my);
}

void
edit_interface_rep::set_pointer (string name) {
  (void) publish_ui_text (
    actor_command_kind::ui_set_pointer, std::move (name));
}

void
edit_interface_rep::set_pointer (
  string curs_name, string mask_name)
{
  curs_name << '\0' << mask_name;
  (void) publish_ui_text (
    actor_command_kind::ui_set_pointer, std::move (curs_name), 1);
}

/******************************************************************************
* Active loci
******************************************************************************/

void
edit_interface_rep::update_mouse_loci () {
  if (is_nil (eb)) {
    locus_new_rects= rectangles ();
    mouse_ids= list<string> ();
    return;
  }

#ifdef USE_EXCEPTIONS
  try {
#endif
  // Radioactive links are native, sometimes asynchronously resolved link
  // regions rather than named loci. Highlight exactly the rectangles used
  // by their link-target hit test, including merged Unicode line boxes.
  rectangles link_regions;
  tree target= eb->message ("link-target", last_x, last_y, link_regions);
  if (!is_tuple (target, "link-target", 1) || !is_atomic (target[1]) ||
      !(starts (target[1]->label, "tmfs://artifact-disambiguation/") ||
        starts (target[1]->label, "tmfs://artifact/")))
    link_regions= rectangles ();
  else link_regions= outlines (link_regions, pixel);
  const path hit= tree_path (path (), last_x, last_y, 0, true);
  if (is_nil (hit)) {
    locus_new_rects= link_regions;
    mouse_ids= list<string> ();
    if (locus_new_rects != locus_rects) notify_change (THE_LOCUS);
    return;
  }
  path cp= path_up (hit);
  tree mt= subtree (et, cp);
  path p = cp;
  list<string> ids1, ids2;
  rectangles rs1, rs2;
  eb->loci (last_x, last_y, 0, ids1, rs1);
  while (rp <= p) {
    ids2 << get_ids (subtree (et, p));
    p= path_up (p);
  }

  locus_new_rects= link_regions;
  mouse_ids= list<string> ();
  if (!is_nil (ids1 * ids2) && !has_changed (THE_FOCUS)) {
    ids1= native_link_mouse_ids (ids1);
    ids2= native_link_mouse_ids (ids2);
    list<tree> l= native_link_active_upwards (mt);
    while (!is_nil (l)) {
      tree lt= l->item;
      path lp= reverse (obtain_ip (lt));
      const auto first= try_admitted_boundary (lp, true);
      const auto last= try_admitted_boundary (lp, false);
      if (first && last) {
        selection sel= eb->find_check_selection (*first, *last);
        rs2 << outlines (sel->rs, pixel);
      }
      l= l->next;
    }
    ids1= native_link_active_ids (ids1);
    ids2= native_link_active_ids (ids2);
    if (is_nil (ids1)) rs1= rectangles ();
    if (is_nil (ids2)) rs2= rectangles ();
    // FIXME: we should keep track which id corresponds to which rectangle
    if (!is_nil (ids1 * ids2)) {
      locus_new_rects= link_regions * rs1 * rs2;
      mouse_ids= ids1 * ids2;
    }
  }
  if (locus_new_rects != locus_rects) notify_change (THE_LOCUS);
#ifdef USE_EXCEPTIONS
  }
  catch (string msg) {}
  handle_exceptions ();
#endif
}

void
edit_interface_rep::update_focus_loci () {
  path p= path_up (tp);
  list<string> ids;
  while (rp <= p) {
    ids << get_ids (subtree (et, p));
    p= path_up (p);
  }
  focus_ids= list<string> ();
  if (!is_nil (ids) && !has_changed (THE_FOCUS)) {
    ids= native_link_active_ids (ids);
    focus_ids= ids;
  }
}

/******************************************************************************
* drag and double click detection for left button
******************************************************************************/

static void*  left_handle  = NULL;
static bool   left_started = false;
static bool   left_dragging= false;
static SI     left_x= 0;
static SI     left_y= 0;
static time_t left_last= 0;
static int    double_click_delay= 500;

void
drag_left_reset () {
  left_started = false;
  left_dragging= false;
  left_x       = 0;
  left_y       = 0;
}

void
disable_double_clicks () {
  left_last -= (double_click_delay + 1);
}

static string
detect_left_drag (void* handle, string type, SI x, SI y, time_t t,
                  int m, SI d) {
  if (left_handle != handle) drag_left_reset ();
  left_handle= handle;
  if (left_dragging && type == "move" && (m&1) == 0)
    type= "release-left";
  if (type == "press-left") {
    left_dragging= true;
    left_started = true;
    left_x       = x;
    left_y       = y;
  }
  else if (type == "move") {
    if (left_started) {
      if (norm (point (x - left_x, y - left_y)) < d) return "wait-left";
      left_started= false;
      return "start-drag-left";
    }
    if (left_dragging) return "dragging-left";
  }
  else if (type == "release-left") {
    if (left_started) drag_left_reset ();
    if (left_dragging) {
      drag_left_reset ();
      return "end-drag-left";
    }
    if ((t >= left_last) && ((t - left_last) <= double_click_delay)) {
      left_last= t;
      return "double-left";
    }
    left_last= t;
  }
  return type;
}

/******************************************************************************
* drag and double click detection for right button
******************************************************************************/

static void*  right_handle  = NULL;
static bool   right_started = false;
static bool   right_dragging= false;
static SI     right_x= 0;
static SI     right_y= 0;
static time_t right_last= 0;

void
drag_right_reset () {
  right_started = false;
  right_dragging= false;
  right_x       = 0;
  right_y       = 0;
  right_last    = 0;
}

static string
detect_right_drag (void* handle, string type, SI x, SI y, time_t t,
                   int m, SI d) {
  if (right_handle != handle) drag_right_reset ();
  right_handle= handle;
  if (right_dragging && type == "move" && (m&4) == 0)
    type= "release-right";
  if (type == "press-right") {
    right_dragging= true;
    right_started = true;
    right_x       = x;
    right_y       = y;
  }
  else if (type == "move") {
    if (right_started) {
      if (norm (point (x - right_x, y - right_y)) < d) return "wait-right";
      right_started= false;
      return "start-drag-right";
    }
    if (right_dragging) return "dragging-right";
  }
  else if (type == "release-right") {
    if (right_started) drag_right_reset ();
    if (right_dragging) {
      drag_right_reset ();
      return "end-drag-right";
    }
    if ((t >= right_last) && ((t - right_last) <= 500)) {
      right_last= t;
      return "double-right";
    }
    right_last= t;
  }
  return type;
}

/******************************************************************************
* dispatching
******************************************************************************/

void
edit_interface_rep::mouse_any (string type, SI x, SI y, int mods, time_t t,
                               array<double> data) {
  //cout << "Mouse any " << type << ", " << x << ", " << y << "; " << mods << ", " << t << ", " << data << "\n";
  if (is_nil (eb)) return;
  if (t < last_t && (last_x != 0 || last_y != 0 || last_t != 0)) {
    //cout << "Ignored " << type << ", " << x << ", " << y << "; " << mods << ", " << t << "\n";
    return;
  }
  if (t > last_event) last_event= t;
  if (type == "move" && (mods & 31) != 0)
    shake_detector.reset ();
  else if (type == "move") {
    SI shake_x= x;
    SI shake_y= y;
    SI shake_pixel= pixel;
    if (N(data) >= 2) {
      shake_x= (SI) tm_round (data[0]);
      shake_y= (SI) tm_round (data[1]);
      shake_pixel= 1;
    }
    if (shake_detector.update (shake_x, shake_y, t, shake_pixel)) {
      tremble_count= min (max (tremble_count, 3) + 4, 28);
      env_change = env_change | (THE_CURSOR + THE_FREEZE);
      last_change= texmacs_time ();
    }
  }

  bool found_flag= false;
  path old_p= eb->find_box_path (last_x, last_y, 0, false, found_flag);
  found_flag= false;
  path new_p= eb->find_box_path (x, y, 0, false, found_flag);
  if (path_up (old_p) != path_up (new_p)) {
    mouse_message ("leave", last_x, last_y);
    mouse_message ("enter", x, y);
  }

  if (!starts (type, "swipe-") && !starts (type, "pinch-") &&
      type != "scale" && type != "rotate" && type != "wheel") {
    last_x= x;
    last_y= y;
    last_t= t;
  }

  heading_cell_bracket heading_bracket;
  bool over_heading_bracket=
    type != "leave" && heading_cell_bracket_at (x, y, heading_bracket);
  if (type == "move" || type == "leave") {
    path hovered= over_heading_bracket ? heading_bracket.heading_path : path ();
    if (hovered != heading_cell_hovered) {
      heading_cell_hovered= hovered;
      notify_change (THE_DECORATIONS);
    }
  }

  bool move_like=
    (type == "move" || type == "dragging-left" || type == "dragging-right");
  if ((!move_like) || (ui_viewport ().attached && !check_event (MOTION_EVENT)))
    update_mouse_loci ();
  if (!is_nil (mouse_ids) && type == "move") {
    notify_change (THE_FREEZE);
    // NOTE: this notification is needed to prevent the window to scroll to
    // the current cursor position when hovering over the locus
    // but a cleaner solution would be welcome
    native_link_follow_ids (mouse_ids, "mouse-over");
  }
  if (type == "move") {
    mouse_message ("move", x, y);
    string pointer_name= "XC_top_left_arrow";
    rectangle r;
    path p;
    int handle= image_resize_handle_at (x, y, r, p);
    if (handle != IMAGE_RESIZE_NONE)
      pointer_name= image_grips[handle].cursor;
    else {
      int row, column;
      handle= table_resize_handle_at (x, y, p, row, column, r);
      if (handle == TABLE_RESIZE_COLUMN)
        pointer_name= "XC_sb_h_double_arrow";
      else if (handle == TABLE_RESIZE_ROW)
        pointer_name= "XC_sb_v_double_arrow";
    }
    if (over_heading_bracket) pointer_name= "XC_hand2";
    set_pointer (pointer_name);
  }

  if (type == "leave")
    set_pointer ("XC_top_left_arrow");
  if ((!move_like) && (type != "enter") && (type != "leave"))
    set_input_normal ();
  if (popup_open && (type != "leave")) {
    (void) publish_ui (actor_command_kind::ui_close_popup);
    popup_open= false;
  }

  if (type == "swipe-left") generic_swipe_left ();
  else if (type == "swipe-right") generic_swipe_right ();
  else if (type == "swipe-up") generic_swipe_up ();
  else if (type == "swipe-down") generic_swipe_down ();
  if (inside_active_graphics (true)) {
    if (type == "pinch-start") {
      native_graphics_canvas_pinch_start ();
      return;
    }
    if (type == "pinch-end") {
      native_graphics_canvas_pinch_end ();
      return;
    }
    if (type == "scale" && N (data) > 0) {
      native_graphics_canvas_pinch_scale (data[0]);
      return;
    }
  }
  if (type == "pinch-start") geometry_pinch_start ();
  if (type == "pinch-end") geometry_pinch_end ();
  if (type == "scale" && N (data) > 0) ::geometry_pinch_scale (data[0]);
  if (type == "rotate" && N (data) > 0) geometry_pinch_rotate (-data[0]);

  if (type == "double-left" && over_heading_bracket) {
    select_heading_cell (heading_bracket);
    heading_cell_pressed= path ();
    (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
    drag_left_reset ();
    heading_fold_toggle_at (as_string (heading_bracket.heading_path));
    return;
  }
  if ((type == "press-left" || type == "start-drag-left") &&
      over_heading_bracket) {
    heading_cell_pressed= heading_bracket.heading_path;
    select_heading_cell (heading_bracket);
    (void) publish_ui (actor_command_kind::ui_mouse_grab, 1);
    return;
  }
  if (!is_nil (heading_cell_pressed) && type == "dragging-left") return;
  if (!is_nil (heading_cell_pressed) &&
      (type == "release-left" || type == "end-drag-left")) {
    heading_cell_pressed= path ();
    (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
    return;
  }

  // A bibliography row is generated content, often entirely a Material link.
  // Select the block on a single click; double-click still follows the link.
  if ((type == "release-left" && mods <= 1) || type == "press-right" ||
      type == "double-left") {
    const path hit= eb->find_tree_path (new_p);
    for (path p= hit; rp < p;) {
      p= path_up (p);
      if (!test_subtree (p)) continue;
      if (is_compound (subtree (et, p), "referenced-materials", 3)) {
        if (type == "double-left") {
          (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
          rectangles regions;
          tree link= eb->message ("link-target", x, y, regions);
          if (is_tuple (link, "link-target", 1) && is_atomic (link[1])) {
            native_link_go_to_url (link[1]->label);
            drag_left_reset ();
          }
          return;
        }
        go_to_correct (p * 1);
        selection_cancel ();
        manual_focus_set (p, true);
        if (type == "press-right") {
          publish_focus_toolbar_state ();
          publish_context_menu (x, y, mods, popup_menu_state_snapshot ());
        }
        else (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
        return;
      }
    }
  }

  if ((type == "press-left" || type == "start-drag-left") &&
      mouse_message ("click", x, y)) {
    start_x= x;
    start_y= y;
    (void) publish_ui (actor_command_kind::ui_mouse_grab, 1);
    return;
  }
  if (type == "dragging-left" && mouse_message ("drag", x, y)) return;
  if ((type == "release-left" || type == "end-drag-left") &&
      mouse_message ("select", x, y)) {
    (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
    return;
  }

  // Region dispatch is a source hit, independent of editable-field admission.
  path mouse_tree_path= tree_path (path (), x, y, 0, true);
  bool over_commutative_diagram= false;
  tree mouse_tree= et;
  for (path p= mouse_tree_path; !is_nil (p); p= p->next) {
    if (is_compound (mouse_tree, "commutative-diagram")) {
      over_commutative_diagram= true;
      break;
    }
    if (is_atomic (mouse_tree) || p->item < 0 || p->item >= N(mouse_tree))
      break;
    mouse_tree= mouse_tree[p->item];
  }

  if (inside_graphics () && !over_commutative_diagram) {
    path gp= search_upwards (GRAPHICS);
    bool b= inside_graphics (type != "release-left");
    if (!is_nil (gp) && gp != previous_gp) {
      if (!is_nil (previous_gp) && type == "move")
	mouse_click (x, y);
      previous_gp= gp;
    }
    if (b) {
      if (mouse_graphics (type, x, y, mods, t, data)) return;
      if (!over_graphics (x, y)) previous_gp= path ();
    }
  }
  
  if (type == "press-left" || type == "start-drag-left") {
    if (mods <= 1 && image_resize_start (x, y)) return;
    if (mods <= 1 && table_resize_start (x, y)) return;
    if (mods > 1) {
      mouse_adjusting = mods;
      mouse_adjust_selection(x, y, mods);
    } else
      mouse_click (x, y);
  }
  if (type == "dragging-left") {
    if (image_resize_active) {
      image_resize_update (x, y);
      return;
    }
    if (table_resize_active) {
      table_resize_update (x, y);
      return;
    }
    if (mouse_adjusting && mods > 1) {
      mouse_adjusting = mods;
      mouse_adjust_selection(x, y, mods);
    } else if (ui_viewport ().attached && check_event (DRAG_EVENT)) return;
    else mouse_drag (x, y);
  }
  if ((type == "release-left" || type == "end-drag-left")) {
    if (image_resize_active) {
      image_resize_update (x, y);
      image_resize_finish (true);
      return;
    }
    if (table_resize_active) {
      table_resize_update (x, y);
      table_resize_finish ();
      return;
    }
    // Wayland may coalesce the last motion before release.  Finish the
    // selection at the release coordinates instead of the last move event.
    if (type == "end-drag-left" && mouse_adjusting == 0)
      mouse_drag (x, y);
    if (!(mouse_adjusting & ShiftMask))
      mouse_select (x, y, mods, type == "end-drag-left");
    mouse_adjusting &= ~mouse_adjusting;
    (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
  }

  if (type == "double-left") {
    (void) publish_ui (actor_command_kind::ui_mouse_grab, 0);
    if (mouse_extra_click (x, y))
      drag_left_reset ();
  }
  if (type == "press-middle") mouse_paste (x, y);
  if (type == "press-right") mouse_adjust (x, y, mods);
  if (type == "press-up") mouse_scroll (x, y, true);
  if (type == "press-down") mouse_scroll (x, y, false);

  if ((type == "press-left") ||
      (type == "release-left") ||
      (type == "end-drag-left") ||
      (type == "press-middle") ||
      (type == "press-right"))
    notify_change (THE_DECORATIONS);

}

/******************************************************************************
* Event handlers
******************************************************************************/

static tree
relativize (tree t, url base) {
  if (is_atomic (t)) return t;
  else {
    tree r (t, N(t));
    for (int i=0; i<N(t); i++)
      r[i]= relativize (t[i], base);
    if (is_func (r, IMAGE) && N(r) >= 1 && is_atomic (r[0])) {
      url name= url_system (r[0]->label);
      if (descends (name, head (base)))
        r[0]= as_string (delta (base, name));
    }
    return r;
  }
}

static void
call_drop_event (string kind, SI x, SI y, SI ticket, time_t t, url base) {
#ifdef QTTEXMACS
  (void) kind; (void) x; (void) y; (void) t;
  extern hashmap<int, tree> payloads;
  tree doc = payloads [ticket];
  payloads->reset (ticket);
  string error;
  if (!materialize_asset_attachments (base, doc, error)) {
    get_current_editor ()->set_message (error, "Drop attachment");
    return;
  }
  get_current_editor ()->insert_tree (relativize (doc, base));
#else
  (void) kind; (void) x; (void) y; (void) ticket; (void) t;
#endif
}

static void
call_mouse_event (string kind, SI x, SI y, SI m, time_t t, array<double> d) {
  native_mouse_event (kind, x, y, m, (double) t, d);
}

static void
delayed_call_mouse_event (string kind, SI x, SI y, SI m, time_t t,
                          array<double> d) {
  native_delayed_mouse_event (kind, x, y, m, (double) t, d);
}

path
edit_interface_rep::document_position_at (SI widget_x, SI widget_y) {
  if (is_nil (eb) || (env_change & (THE_TREE + THE_ENVIRONMENT)) != 0)
    apply_changes ();
  return tree_path (path (), SI (widget_x / magf), SI (widget_y / magf), 0);
}

void
edit_interface_rep::handle_mouse (string kind, SI x, SI y, int m, time_t t,
                                  array<double> data) {
  if (buf == nullptr) return;
  bool started= false;
#ifdef USE_EXCEPTIONS
  try {
#endif
  if (is_nil (eb) || (env_change & (THE_TREE + THE_ENVIRONMENT)) != 0) {
    //cout << "handle_mouse in " << buf->name << ", " << got_focus << LF;
    //cout << kind << " (" << x << ", " << y << "; " << m << ", " << data << ")"
    //     << " at " << t << "\n";
    if (!got_focus) return;
    apply_changes ();
  }
  start_editing ();
  started= true;
  x= ((SI) (x / magf));
  y= ((SI) (y / magf));
  if (mouse_enunciation_slot (kind, x, y)) {
    end_editing ();
    return;
  }
  // Consume overlay input before document drag and double-click recognition.
  if (mouse_link_peek (kind, x, y, m, data)) {
    end_editing ();
    return;
  }
  if (kind == "press-left" || kind == "release-left" || kind == "touch-open")
    hanging_reanchor_pending= true;
  //cout << kind << " (" << x << ", " << y << "; " << m << ", " << data << ")"
  //     << " at " << t << "\n";

  if (kind == "drop") {
    call_drop_event (kind, x, y, m, t, buf->name);
    if (inside_graphics (true))
      mouse_graphics ("drop-object", x, y, m, t, data);
  }
  else {
    string rew= kind;
    SI dist= (SI) (5 * PIXEL / magf);
    rew= detect_left_drag ((void*) this, rew, x, y, t, m, dist);
    if (rew == "start-drag-left") {
      call_mouse_event (rew, left_x, left_y, m, t, data);
      delayed_call_mouse_event ("dragging-left", x, y, m, t, data);
    }
    else {
      rew= detect_right_drag ((void*) this, rew, x, y, t, m, dist);
      if (rew == "start-drag-right") {
        call_mouse_event (rew, right_x, right_y, m, t, data);
        delayed_call_mouse_event ("dragging-right", x, y, m, t, data);
      }
      else call_mouse_event (rew, x, y, m, t, data);
    }
  }
  end_editing ();
#ifdef USE_EXCEPTIONS
  }
  catch (string msg) {
    if (started) cancel_editing ();
  }
  handle_exceptions ();
#endif
}
