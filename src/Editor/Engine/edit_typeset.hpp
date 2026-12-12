
/******************************************************************************
* MODULE     : edit_typeset.hpp
* DESCRIPTION: the typeset structure for the mathematical editor
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef EDIT_TYPESET_H
#define EDIT_TYPESET_H
#include "Typesetting/env.hpp"
#include "Typesetting/typesetter.hpp"
#include "Editor/editor.hpp"
#include "hashset.hpp"
#include "heading_word_count.hpp"
#include "App/Runtime/thumbnail_snapshot.hpp"
#include "Document/Model/slide_motion.hpp"
#include "Document/State/directory_session.hpp"

class document_rep;
namespace athena::slides { struct deck_structure; }
class evaluation_environment_checkpoint;
struct cursor_environment_checkpoint;
struct source_occurrence;
class edit_typeset_rep: virtual public editor_rep {
public:
  struct playback_step {
    int slide;
    box title;
    tree tint;
  };
protected:
  tree the_style;                         // document style
  std::shared_ptr<const cursor_environment_checkpoint> prepared_cursor;
  std::vector<std::shared_ptr<const cursor_environment_checkpoint>> cursor_contexts;
  std::unique_ptr<evaluation_environment_checkpoint> pre; // styles/init state
  tree initial_background;
  struct page_geometry {
    SI page_width[2], pages_width[2], page_height[2];
    int packet, offset;
  } prepared_page_geometry;
  bool page_geometry_from_layout= false;
  // Advances when the owning editor actually produces a new box layout.
  std::uint64_t thumbnail_layout_revision_= 1;
  box slideshow_pages;
  std::vector<playback_step> slideshow_steps;
  std::vector<playback_step> layout_playback_steps (edit_env presentation,
    const athena::slides::deck_structure& deck);
  std::vector<athena::slides::motion::page> slideshow_motion;
  hashmap<string,tree> init;              // environment changes w.r.t. style
  hashmap<string,tree> fin;               // environment changes w.r.t. doc
  hashmap<string,tree> grefs;             // global references
  bool compound_counter_view= false;
  tree compound_incoming_counters= tree (COLLECTION);
  hashset<string> compound_counter_variables;
  hashset<string> folded_headings;         // screen-only folded heading paths
  hashset<string> folded_tocs;             // explicit screen-only ToC states
  hashset<string> unfolded_tocs;
  hashmap<path,tree> folded_source_pairs;  // source/display pairs for projected containers
  bool fold_view_active;                   // screen typesetter uses folded tree
  bool fold_view_rebuild;                  // recreate screen typesetter
  bool fold_view_has_toc;                  // source tree contains a ToC
  int  heading_word_count_cache_hash;       // source hash for cached counts
  array<heading_word_count_entry> heading_word_count_cache;
  hashmap<path,int> heading_word_count_cache_map;
  edit_env env;                           // the environment for typesetting
  typesetter ttt;                         // the (not) yet typesetted document
  std::unique_ptr<athena::derived::directory_session> directory_views;
  string directory_source;
  bool directory_views_changed= false;
  void prepare_directory_owner ();
  void prepare_directory_views (tree source);

protected:
  typesetter           get_typesetter () override;
  tree                 get_style () override;
  void                 set_style (tree t) override;
  hashmap<string,tree> get_init () override;
  hashmap<string,tree> get_fin () override;
  hashmap<string,tree> get_ref () override;
  hashmap<string,tree> get_att () override;
  void                 set_init (hashmap<string,tree> init= tree ("?")) override;
  void                 add_init (hashmap<string,tree> init) override;
  void                 set_fin (hashmap<string,tree> fin) override;
  void                 set_ref (hashmap<string,tree> ref) override;
  void                 set_att (hashmap<string,tree> att) override;
  tree                 folded_screen_tree ();
  bool                 heading_fold_set_current (bool folded, bool toggle);
  std::shared_ptr<const source_occurrence> source_occurrence_at (
    path source, const tree& value,
    const athena::contracts::evaluation_boundary_handle& selected);
  std::shared_ptr<const cursor_environment_checkpoint> prepared_context_at (
    path source, athena::contracts::evaluation_boundary_handle selected);
  std::shared_ptr<const evaluation_environment_checkpoint> conversion_context_at (path source);
  std::shared_ptr<const evaluation_environment_checkpoint> prepare_document_context () override;
  void prepare_initial_background ();
  void prepare_page_geometry ();
  std::shared_ptr<const evaluation_environment_checkpoint> prepare_macro_argument (
    tree invocation, int argument, const evaluation_environment_checkpoint& context) override;
  std::shared_ptr<const evaluation_environment_checkpoint> prepare_tree_position (
    tree source, path position, const evaluation_environment_checkpoint& context) override;
  athena::document_node::source_contract_preparation
    prepare_source_identity_contracts () override;

public:
  edit_typeset_rep ();
  ~edit_typeset_rep () override;
  void clear_local_info () override;
  void prepare_cursor_environment () override;
  void publish_derived_directories () override;
  void set_field_environment (
    std::shared_ptr<const athena::contracts::detached_environment>) override;
  std::shared_ptr<const evaluation_environment_checkpoint> cursor_context_at (
    path source, athena::contracts::evaluation_boundary_handle selected) override;
  std::shared_ptr<const evaluation_environment_checkpoint> occurrence_context_at (
    path source, path anchor, athena::contracts::evaluation_boundary_handle selected) override;
  bool cursor_occurrence_admitted (
    path source, const athena::contracts::evaluation_boundary_handle& selected) override;
  bool set_enunciation_editing_id (const std::string& id) override;
  std::shared_ptr<const evaluation_environment_checkpoint> title_field_context (
    const string& id) override;
  void set_data (new_data data) override;
  void get_data (new_data& data) override;

  // Owner-actor operations. This overlay belongs to one view, never buffer init.
  void set_compound_counters (const tree& state);
  void clear_compound_counters ();
  tree evaluate_compound_counters (const tree& incoming);
  tree compound_counter_environment ();

  SI       as_length (string l) override;
  string   add_lengths (string l1, string l2) override;
  string   sub_lengths (string l1, string l2) override;
  string   max_lengths (string l1, string l2) override;
  string   min_lengths (string l1, string l2) override;
  string   multiply_length (double x, string l) override;
  bool     is_length (string s) override;
  double   divide_lengths (string l1, string l2) override;

  void     init_update () override;
#ifdef EXPERIMENTAL
  void     environment_update ();
#endif
  tree     get_full_env () override;
  bool     defined_at_cursor (string var_name) override;
  bool     defined_at_init (string var_name) override;
  bool     defined_in_init (string var_name) override;
  tree     get_env_value (string var_name, path p) override;
  tree     get_env_value (string var_name) override;
  tree     get_init_value (string var_name) override;
  string   get_env_string (string var_name) override;
  string   get_init_string (string var_name) override;
  int      get_env_int (string var_name) override;
  int      get_init_int (string var_name) override;
  double   get_env_double (string var_name) override;
  double   get_init_double (string var_name) override;
  color    get_env_color (string var_name) override;
  color    get_init_color (string var_name) override;
  language get_env_language () override;
  int      get_page_count () override;
  std::vector<thumbnail_page_bounds> thumbnail_page_geometry ();
  std::uint64_t thumbnail_layout_revision () const noexcept {
    return thumbnail_layout_revision_;
  }
  struct thumbnail_paint_target {
    box page;
    SI offset_x= 0;
    SI offset_y= 0;
  };
  thumbnail_paint_target thumbnail_page_box (int index);
  void prepare_slideshow_pages ();
  playback_step slideshow_step (int index) const {
    return slideshow_steps.empty () ? playback_step {index, {}, {}} : slideshow_steps.at (index);
  }
  thumbnail_paint_target slideshow_page_box (int index);
  const std::vector<athena::slides::motion::page>& slideshow_motion_pages () const { return slideshow_motion; }
  bool paint_thumbnail_page (renderer ren, const thumbnail_paint_target& target);
  SI       get_page_width (bool deco) override;
  SI       get_pages_width (bool deco) override;
  SI       get_page_height (bool deco) override;
  SI       get_total_width (bool deco) override;
  SI       get_total_height (bool deco) override;

  tree     exec (tree t, const evaluation_environment_checkpoint& context,
                 hashmap<string,tree> overlay, bool expand_refs= true);
  tree     exec_texmacs (tree t, path p) override;
  tree     exec_texmacs (tree t) override;
  tree     exec_verbatim (tree t, path p) override;
  tree     exec_verbatim (tree t) override;
  tree     exec_html (tree t, path p) override;
  tree     exec_html (tree t) override;
  tree     exec_latex (tree t, path p) override;
  tree     exec_latex (tree t) override;
  tree     texmacs_exec (tree t) override;
  tree     var_texmacs_exec (tree t) override;


  void     change_style (tree style) override;
  tree     get_init_all () override;
  void     init_env (string var, tree by) override;
  void     init_default (string var) override;
  void     init_style () override;
  void     init_style (string style) override;
  tree     get_ref (string key) override;
  tree     get_att (string key) override;
  void     set_ref (string key, tree im) override;
  void     set_att (string key, tree im) override;
  void     reset_ref (string key) override;
  void     reset_att (string key) override;
  array<string> find_refs (string val, bool global) override;
  array<string> list_refs (bool global) override;
  array<string> list_atts (bool global) override;

  void     typeset_style_use_cache (tree style);
  void     typeset_preamble () override;
  void     typeset_prepare ();
  void     typeset_invalidate_env () override;
  void     typeset_invalidate (path p) override;
  void     typeset_invalidate_presentation (path p) override;
  void     typeset_invalidate_all () override;
  void     typeset_refresh_radioactive_links () override;
  SI       typeset_enunciation_slot_width (tree content) override;
  bool     heading_fold_toggle () override;
  bool     heading_fold_current () override;
  bool     heading_unfold_current () override;
  bool     heading_fold_toggle_at (string p) override;
  void     heading_unfold_all () override;
  array<heading_cell_range> heading_cell_ranges () override;
  int      heading_word_count_at (path p) override;
  bool     toc_fold_set_at (path p, bool folded) override;
  void     typeset_sub (SI& x1, SI& y1, SI& x2, SI& y2);
  void     typeset (SI& x1, SI& y1, SI& x2, SI& y2) override;
  void     typeset_forced () override;

  friend class tm_window_rep;
  friend class tm_server_rep;
};

#endif // defined EDIT_TYPESET_H
