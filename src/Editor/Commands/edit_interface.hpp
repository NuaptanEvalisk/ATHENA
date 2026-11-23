
/******************************************************************************
* MODULE     : edit_interface.hpp
* DESCRIPTION: the interface for TeXmacs
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef EDIT_INTERFACE_H
#define EDIT_INTERFACE_H
#include "Editor/editor.hpp"
#include "Math/Tools/commutative_diagram_native.hpp"
#include "heading_word_count.hpp"
#include "tree_spell.hpp"
#include "Editor/Commands/pointer_shake_detector.hpp"
#include "Editor/Commands/resize_viewport_restore.hpp"
#include "tm_timer.hpp"
#include "widget.hpp"
#include <vector>
#include <map>
#include <set>
#include <string>

#define INPUT_NORMAL      0
#define INPUT_SEARCH      1
#define INPUT_SPELL       3
#define INPUT_COMPLETE    4

string MODE_LANGUAGE (string mode);
// The editor's effective canvas color, including the user's white-background
// override. Thumbnail and interactive painting must use the same source.
tree effective_document_background (tree bg);
struct source_occurrence;

struct heading_cell_bracket {
  int  level;
  path heading_path;
  path selection_start;
  path selection_end;
  SI   y1;
  SI   y2;
  bool folded;
  bool table_of_contents;

  heading_cell_bracket ():
    level (0), heading_path (), selection_start (), selection_end (),
    y1 (0), y2 (0), folded (false), table_of_contents (false) {}
};

class edit_interface_rep: virtual public editor_rep {
protected:
  incremental_spell_cache live_spelling;
  bool live_spelling_dirty= true;
  time_t live_spelling_next= 0;
  unsigned long live_spelling_dictionary_revision= 0;
  void update_live_spelling ();
  int           env_change;    // which things have been changed ?
  time_t        last_change;   // time of last processed change
  time_t        last_update;   // time of last update of menu, icons and footer
  time_t        last_event;    // time of last event
  bool          full_screen;   // full screen mode ?
  bool          got_focus;     // do we have keyboard focus ?
  bool          cursor_blink_visible;
  string        sh_s;          // current string for shortcuts
  double        sh_mark;       // 0 or mark for undoing shortcut
  std::shared_ptr<const evaluation_environment_checkpoint> shortcut_environment;
  bool          pre_edit_skip; // temporarily disabled pre-edit mechanism
  string        pre_edit_s;    // pre-edit string
  double        pre_edit_mark; // 0 or mark for undoing pre-edit
  std::uint64_t pre_edit_generation= 0;
  std::uint64_t reference_preview_generation= 0;
  bool          popup_open;    // popup lifetime is owned by the Qt proxy
  tree          message_l;     // a left message to display
  tree          message_r;     // a right message to display
  tree          last_l;        // last displayed left message
  tree          last_r;        // last displayed right message
  double        zoomf;         // the current zoom factor
  double        magf;          // the current magnification factor
  SI            pixel;         // current size of a pixel on the screen
  SI            zpixel;        // pixel multiplied by zoom factor
  rectangles    copy_always;   // for wiping out cursor
  int           input_mode;    // INPUT_NORMAL, INPUT_SEARCH

protected:
  SI            last_x, last_y;
  time_t        last_t;
  SI            start_x, start_y;
  SI            end_x, end_y;
  int           tremble_count;
  pointer_shake_detector shake_detector;
  bool          table_selection;
  commutative_diagram_session_ptr commutative_diagram_session_;
  path commutative_diagram_grid_path_;
  path enunciation_slots_path_;
  uint64_t enunciation_slot_request_= 0;
  bool enunciation_slot_mouse_= false;
  string enunciation_slot_field_, enunciation_slot_geometry_;
  int enunciation_slot_index_= 0;
  path enunciation_slot_box_path_;
  std::shared_ptr<const evaluation_environment_checkpoint> enunciation_slot_context_;
  void refresh_enunciation_slots ();
  void refresh_enunciation_slot_geometry ();
  struct prooftrack_geometry;
  std::shared_ptr<prooftrack_geometry> prooftrack_geometry_;
  void refresh_prooftrack_geometry ();
  bool mouse_enunciation_slot (string kind, SI x, SI y);
  int           mouse_adjusting;  // mask with active key modifiers upon click
  bool          image_resize_active;
  int           image_resize_handle;
  path          image_resize_path;
  SI            image_resize_start_x, image_resize_start_y;
  SI            image_resize_x1, image_resize_y1;
  SI            image_resize_x2, image_resize_y2;
  rectangles    image_resize_rects;
  box           image_resize_box;
  picture       image_resize_picture;
  int           image_resize_alpha= 255;
  SI            image_resize_width= 0, image_resize_height= 0;
  string        image_resize_value;
  bool          table_resize_active;
  int           table_resize_handle;
  path          table_resize_format_path;
  int           table_resize_row, table_resize_column;
  SI            table_resize_start_x, table_resize_start_y;
  SI            table_resize_initial_size;
  string        table_resize_value;
  rectangles    selection_rects;
  array<rectangles> alt_selection_rects;
  array<rectangles> spell_selection_rects;
  rectangle     last_visible;
  rectangles    env_rects;
  rectangles    foc_rects;
  cursor        oc;
  bool          temp_invalid_cursor;
  array<string> completions;
  string        completion_prefix;
  int           completion_pos;
  std::uint64_t completion_session= 0;
  path          completion_cursor;
  string        completion_original;
  bool          completion_hybrid= false;
  array<string> hybrid_completion_labels;
  path          pending_hybrid_completion;
  string        pending_hybrid_prefix;
  bool complete_hybrid ();
  void complete_hybrid_after_layout ();
  bool completion_index_valid= false;
  struct completion_scan_frame {
    path position;
    int next= -1;
    std::shared_ptr<const evaluation_environment_checkpoint> context;
    std::vector<athena::text::word_span> words;
  };
  struct completion_chunk {
    std::map<std::string, int> words, scanning;
    std::vector<completion_scan_frame> stack;
    std::shared_ptr<const source_occurrence> occurrence;
    std::shared_ptr<const evaluation_environment_checkpoint> context;
    std::uint64_t checked= 0;
    bool complete= false, pending= false;
  };
  std::map<int, completion_chunk> completion_chunks;
  std::map<std::string, std::map<int, int>> completion_words;
  std::set<int> completion_dirty_chunks;
  std::shared_ptr<const evaluation_environment_checkpoint> completion_layout;
  std::uint64_t completion_generation= 0;
  int completion_review= 0, completion_review_remaining= 0;
  bool completion_waiting= false;
  bool completion_requested= false;
  path pending_text_completion;
  string pending_text_original, pending_text_prefix;
  bool pending_text_realtime= false;
  void update_completion_index ();
  void complete_text_after_layout ();
  bool complete_text (string prefix, bool realtime);
  array<string> indexed_completions (string prefix);
  struct link_peek_layer {
    string target;
    url source;
    box content;
    rectangle bounds;
    SI scroll_y= 0;
    bool uses_node_references= false;
    std::vector<std::string> ancestry;
  };
  std::vector<link_peek_layer> link_peeks;
  bool          link_peek_pressed= false;
  string        link_peek_pressed_target;
  renderer      shadow;
  SI            vx1, vy1, vx2, vy2;
  rectangles    stored_rects;
  renderer      stored;
  rectangles    locus_new_rects;
  rectangles    locus_rects;
  list<string>  mouse_ids;
  list<string>  focus_ids;
  int           cur_sb, cur_wb;
  SI            cur_wx, cur_wy;
  SI            resize_wx, resize_wy;
  rectangles    keys_rects;
  bool          pending_idle_menu_update;
  bool          pending_idle_footer_update;
  bool          external_center_message_active;
  time_t        typewriter_manual_scroll_time;
  path          typewriter_manual_scroll_path;
  bool          hanging_reanchor_pending= false;
  resize_viewport_restore_state resize_viewport_restore;
  std::uint64_t programmatic_scroll_generation;
  int           live_statistics_cache_hash;
  athena_document_statistics live_statistics_cache;
  bool          heading_cell_cache_valid;
  array<heading_cell_bracket> heading_cell_cache;
  path          heading_cell_pressed;
  path          heading_cell_hovered;

public:
  void clear_link_peek ();
  bool dismiss_link_peek ();
  int link_peek_at (SI x, SI y, SI margin= 0);
  string link_peek_hit (int layer, SI x, SI y);
  bool mouse_link_peek (string type, SI x, SI y, int modifiers,
                        array<double> data);
  void update_link_peek (SI x, SI y, int modifiers);
  bool prepare_link_peek (link_peek_layer& peek, SI width);
  void draw_link_peek (renderer ren);
  void refresh_node_references (bool document);
  edit_interface_rep ();
  ~edit_interface_rep () override;
  operator tree ();
  void suspend () override;
  void resume () override;
  void keyboard_focus_on (string field) override;
  void broadcast_message (string message) override;
  void get_size (SI& wx, SI& wy);

  /* routines for dealing with shrinked coordinates */
  int  get_pixel_size () override;
  SI   get_visible_width () override;
  SI   get_visible_height () override;
  SI   get_window_width () override;
  SI   get_window_height () override;
  SI   get_window_x () override;
  SI   get_window_y () override;
  SI   get_canvas_x () override;
  SI   get_canvas_y () override;
  SI   get_scroll_x () override;
  SI   get_scroll_y () override;
  SI   get_cursor_x () override;
  SI   get_cursor_y () override;
  void set_zoom_factor (double zoom);
  void invalidate (SI x1, SI y1, SI x2, SI y2) override;
  void invalidate (rectangles rs) override;
  void invalidate_all () override;
  void update_visible ();
  void scroll_to (SI x, SI y) override;
  void scroll_to_if_user_unchanged (SI x, SI y,
                                    std::uint64_t user_scroll_generation);
  void set_extents (SI x1, SI y1, SI x2, SI y2);
  SI   interface_scrollbar_width () const;

  /* repainting the window */
  void draw_background (renderer ren, SI x1, SI y1, SI x2, SI y2);
  void draw_text (renderer ren, rectangles& l);
  void draw_surround (renderer ren, rectangle r);
  void draw_context (renderer ren, rectangle r);
  void draw_env (renderer ren);
  void draw_cursor (renderer ren);
  void draw_selection (renderer ren, rectangle r);
  void draw_graphics (renderer ren);
  void draw_heading_cell_brackets (renderer ren, rectangle r);
  void draw_keys (renderer ren);
  void draw_pre (renderer win, renderer ren, rectangle r);
  void draw_post (renderer win, renderer ren, rectangle r);
  void draw_with_shadow (renderer win, rectangle r);
  void draw_with_stored (renderer win, rectangle r);

  /* handle changes */
  void notify_change (int env_set, int env_unset = 0) override;
  void source_indexes_changed (path p, bool text_only) override;
  void live_spelling_announce (modification mod) override;
  void publish_live_spelling () override;
  bool has_changed (int question) override;
  int  idle_time (int event_type= ANY_EVENT) override;
  int  change_time () override;
  void update_menus () override;
  int  find_alt_selection_index (range_set alt_sel, SI y, int b, int e);
  void apply_changes () override;

  /* miscellaneous */
  void compute_env_rects (path p, path focus, rectangles& rs, bool recurse,
                         SI outline_width, const cursor_navigation&);
  void cursor_visible ();
  void selection_visible ();
  void full_screen_mode (bool flag) override;
  void before_menu_action () override;
  void after_menu_action () override;
  void cancel_menu_action () override;
  cursor search_cursor (path p) override;
  selection search_selection (path start, path end) override;
  rectangle get_window_extents () override;

  /* keyboard handling */
  int  get_input_mode () override;
  void set_input_mode (int mode) override;
  void set_input_normal () override;
  bool in_normal_mode () override;
  bool in_search_mode () override;
  bool in_spell_mode () override;
  bool kbd_get_command (string which, string& help, command& cmd) override;
  void cancel_pre_edit ();
  void delay_pre_edit (string key, time_t time);
  void delay_reference_preview ();
  void queue_pre_edit (std::string key, time_t time, std::uint64_t generation, int delay);
  void interrupt_shortcut () override;
  bool try_shortcut (string comb);
  tree kbd (string s) override;
  tree kbd_shortcut (string s) override;
  void key_press (string key) override;
  bool commutative_diagram_keypress (string key);
  path commutative_diagram_body_path ();
  void emulate_keyboard (string keys, string action= "") override;
  bool complete_try () override;
  bool complete_try_realtime ();
  void complete_start (string prefix, array<string> compls) override;
  void complete_choose (std::uint64_t session, int index, bool activate= false) override;
  bool complete_keypress (string key) override;

  /* mouse handling */
  void mouse_any (string s, SI x, SI y, int m, time_t t, array<double> d) override;
  bool mouse_message (string message, SI x, SI y) override;
  bool commutative_diagram_pointer_event (
    string message, double x, double y, path diagram_path);
  void commutative_diagram_action (
    native_cd_action action, string first= "", string second= "") override;
  color mouse_clickable_color () override;
  void mouse_click (SI x, SI y) override;
  bool mouse_extra_click (SI x, SI y) override;
  void mouse_drag (SI x, SI y) override;
  void mouse_select (SI x, SI y, int mods, bool drag) override;
  void mouse_paste (SI x, SI y) override;
  void mouse_adjust (SI x, SI y, int mods) override;
  void mouse_touch_context (SI x, SI y, std::uint64_t request);
  void publish_context_menu (SI x, SI y, int mods,
                             actor_popup_menu_snapshot popup);
  void mouse_adjust_selection (SI x, SI y, int mods) override;
  void mouse_scroll (SI x, SI y, bool up) override;
  bool selected_image_path (path& p);
  bool image_bounds (path p, rectangle& r);
  rectangles image_resize_handles (rectangle r);
  int  image_resize_handle_at (SI x, SI y, rectangle& r, path& p);
  bool image_resize_start (SI x, SI y);
  bool image_resize_update (SI x, SI y);
  void image_resize_finish (bool commit= false);
  void draw_image_resize_handles (renderer ren, rectangle r);
  bool table_cell_bounds (path fp, int row, int column, rectangle& r);
  int  table_resize_handle_at (SI x, SI y, path& fp, int& row,
                               int& column, rectangle& r);
  bool table_resize_start (SI x, SI y);
  bool table_resize_update (SI x, SI y);
  void table_resize_finish ();
  array<heading_cell_bracket> heading_cell_brackets ();
  bool heading_cell_bracket_at (SI x, SI y, heading_cell_bracket& bracket);
  void select_heading_cell (heading_cell_bracket bracket);
  cursor get_cursor () override;
  array<SI> get_mouse_position () override;
  void set_pointer (string name) override;
  void set_pointer (string curs_name, string mask_name) override;
  void update_mouse_loci ();
  void update_focus_loci ();

  /* the footer */
  tree compute_text_footer (tree st, const evaluation_environment_checkpoint&);
  tree compute_operation_footer (tree st, const athena::contracts::contract_scope&);
  tree compute_compound_footer (tree t, path p, const athena::contracts::contract_scope&);
  void set_left_footer (tree l);
  void set_center_footer (tree c);
  void set_right_footer (tree r);
  void set_right_footer ();
  tree live_statistics_footer ();
  void set_footer ();
  void set_status_hint (tree l, tree r= "") override;
  void set_message (tree l, tree r= "", bool temp= false) override;
  void recall_message () override;
  void handle_center_message_state (bool active) override;

  /* event handlers */
  bool is_editor_widget () override;
  bool is_embedded_widget () override;
  void handle_get_size_hint (SI& w, SI& h) override;
  void handle_notify_resize (
    SI w, SI h, SI old_vy2, bool old_viewport_valid,
    std::uint64_t old_programmatic_scroll_generation,
    std::uint64_t old_user_scroll_generation) override;
  void handle_keypress (string key, time_t t) override;
  void handle_text_input (string text, time_t t) override;
  void handle_keyboard_focus (bool has_focus, time_t t) override;
  bool open_enunciation_slot (string field, int index,
                              uint64_t expected_request= 0) override;
  void handle_cursor_blink (bool visible) override;
  void handle_user_scroll (time_t t) override;
  void handle_mouse (string k, SI x, SI y, int m, time_t t, array<double> d) override;
  double handle_get_zoom_factor () override;
  path document_position_at (SI widget_x, SI widget_y) override;
  void handle_set_zoom_factor (double zoomf) override;
  void handle_clear (renderer win, SI x1, SI y1, SI x2, SI y2) override;
  void handle_repaint (renderer win, SI x1, SI y1, SI x2, SI y2) override;

  friend class tm_window_rep;
};

#endif // defined EDIT_INTERFACE_H
