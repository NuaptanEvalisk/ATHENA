
/******************************************************************************
* MODULE     : editor.cpp
* DESCRIPTION: routines for the editor
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Editor/Engine/edit_main.hpp"
#include "Document/Model/slide_outline.hpp"
#include "UI/Qt/Document/QTMSlideScene.hpp"
#include "UI/Qt/Document/QTMSlideTimeline.hpp"
#include "boot.hpp"
#include "Domains/References/node_reference_export.hpp"
#include "file.hpp"
#include "sys_utils.hpp"
#include "printer.hpp"
#include "Rendering/Pdf/pdf_hummus_renderer.hpp"
#include "Rendering/Pdf/pdf_export_options.hpp"
#include "Document/Convert/Generic/conversion_registry.hpp"
#include "convert.hpp"
#include "Document/Convert/Verbatim/verbatim.hpp"
#include "Typesetting/Env/local_environment.hpp"
#include "Typesetting/typesetter.hpp"
#include "Document/NodeContracts/execution_state.hpp"
#include "Document/NodeContracts/builtin_contracts.hpp"
#include "cursor_navigation.hpp"
#include "message.hpp"
#include <setjmp.h>
#include <stdexcept>
#include "image_files.hpp"
#include "Document/Convert/Generic/image_conversion.hpp"
#include "iterator.hpp"
#include "App/Runtime/actor_ui_bridge.hpp"
#include "App/Runtime/execution_context.hpp"
#include "App/Window/tm_frame.hpp"
#include "iterator.hpp"

#ifdef EXPERIMENTAL
#include "../../Typesetting/Style/Memorizer/clean_copy.hpp"
#endif


#ifdef QTTEXMACS
#include "UI/Qt/Toolkit/qt_gui.hpp"
#include "UI/Qt/Toolkit/qt_utilities.hpp"
#endif

/******************************************************************************
* Constructors and destructor
******************************************************************************/

editor_rep::editor_rep ():
  simple_widget_rep (), cvw (NULL), mvw (NULL),
  runtime_view_id (ATHENA_NO_VIEW), ui_endpoint (nullptr),
  et (current_document_tree ()), rp (),
  progressive_typeset_pending (false), progressive_typeset_continue (false) {
  std_warning << "warning, this virtual constructor should never be called\n";
}

editor_rep::editor_rep (server_rep* sv2, buffer_document_state* buf2):
  simple_widget_rep (), sv (sv2), cvw (NULL), mvw (NULL),
  runtime_view_id (ATHENA_NO_VIEW), ui_endpoint (nullptr),
  buf (buf2),
  et (buf2->document), rp (buf2->root_path),
  progressive_typeset_pending (false), progressive_typeset_continue (false) {}

bool
editor_rep::schedule_progressive_typeset () {
  if (!progressive_typeset_pending || progressive_typeset_continue)
    return false;
  progressive_typeset_continue= true;
  notify_change (THE_TREE | THE_EXTENTS | THE_FREEZE);
  return true;
}

void
editor_rep::remember_cursor_display (path bp) {
  cursor_display_root= is_nil (bp) ? box () : eb;
  cursor_display_path= bp;
  cursor_display_source= tp;
}

cursor
editor_rep::current_display_cursor (athena::text::caret_affinity affinity) {
  if (cursor_display_root == eb && cursor_display_source == tp &&
      !is_nil (cursor_display_path)) {
    cursor_display_path= eb->with_cursor_affinity (cursor_display_path, affinity);
    return eb->find_cursor (cursor_display_path);
  }
  bool found;
  path bp;
  if (!is_nil (cursor_display_root) && cursor_display_source == tp &&
      !is_nil (cursor_display_path)) {
    const auto boundary= cursor_display_root->find_source_boundary (cursor_display_path);
    if (boundary && cursor_occurrence_admitted (tp, boundary))
      bp= eb->find_occurrence_box_path (tp, boundary, found);
  }
  if (is_nil (bp)) bp= eb->find_box_path (tp, found);
  bp= eb->with_cursor_affinity (bp, affinity);
  cursor result= eb->find_cursor (bp);
  result->valid= found;
  remember_cursor_display (found ? bp : path ());
  return result;
}

athena::contracts::evaluation_boundary_handle
editor_rep::cursor_source_boundary () {
  if (cursor_display_root != eb || cursor_display_source != tp ||
      is_nil (cursor_display_path)) return {};
  return cursor_display_root->find_source_boundary (cursor_display_path);
}

std::shared_ptr<const evaluation_environment_checkpoint>
editor_rep::cursor_context_at (path source) {
  if (cursor_display_root == eb && cursor_display_source == tp &&
      !is_nil (cursor_display_path))
    return display_context_at (source, cursor_display_path);
  return cursor_context_at (source,
    path_up (source) <= path_up (tp) ? cursor_source_boundary () : nullptr);
}

std::shared_ptr<const evaluation_environment_checkpoint>
editor_rep::display_context_at (path source, path display) {
  const path anchor= eb->find_tree_path (display);
  box displayed= eb;
  path remaining= display;
  while (true) {
    const auto& boundary= displayed->source_boundary;
    if (boundary && cursor_occurrence_admitted (source, boundary))
      return occurrence_context_at (source, anchor, boundary);
    if (is_nil (remaining) || is_atom (remaining) || displayed->subnr () == 0) break;
    displayed= displayed[remaining->item];
    remaining= remaining->next;
  }
  return occurrence_context_at (source, anchor, eb->find_source_boundary (display));
}

bool
editor_rep::is_current_editor () {
  const ExecutionContext* context= current_execution_context ();
  return context != nullptr && context->editor == this &&
         context->view_id == runtime_view_id;
}

actor_viewport_snapshot
editor_rep::ui_viewport () const {
  ASSERT (ui_endpoint != nullptr, "editor has no UI endpoint");
  return ui_endpoint->viewport ();
}

bool
editor_rep::publish_ui (
  actor_command_kind kind, std::uint64_t argument0,
  std::uint64_t argument1, std::uint64_t argument2,
  std::uint64_t argument3) {
  return ui_endpoint != nullptr &&
    ui_endpoint->publish (kind, ATHENA_NO_BLOB, argument0, argument1,
                          argument2, argument3);
}

bool
editor_rep::publish_ui_text (
  actor_command_kind kind, string text, std::uint64_t argument0,
  std::uint64_t argument1, std::uint64_t argument2,
  std::uint64_t argument3) {
  return ui_endpoint != nullptr &&
    ui_endpoint->publish_text (kind, std::move (text), argument0, argument1,
                               argument2, argument3);
}

bool
editor_rep::publish_ui_text_pair (
  actor_command_kind kind, string first, string second,
  std::uint64_t argument0, std::uint64_t argument1,
  std::uint64_t argument2, std::uint64_t argument3) {
  return ui_endpoint != nullptr &&
    ui_endpoint->publish_text_pair (kind, std::move (first), std::move (second),
                                    argument0, argument1, argument2, argument3);
}

edit_main_rep::edit_main_rep (server_rep* sv, buffer_document_state* buf):
  editor_rep (sv, buf), props (UNKNOWN), ed_obs (edit_observer (this))
{
#ifdef EXPERIMENTAL
  cct= copy (subtree (et, rp));
  copy_ip (subtree (et, rp), cct);
#endif
  attach_observer (subtree (et, rp), ed_obs);
  notify_change (THE_TREE);
  const cursor_navigation structural ({athena::contracts::builtin_contracts ()});
  tp= rp * structural.correct_cursor (subtree (et, rp), path (0));
}

edit_main_rep::~edit_main_rep () {
  detach_observer (subtree (et, rp), ed_obs);
#ifdef EXPERIMENTAL
  mem= memorizer ();
#endif
}

editor
new_editor (server_rep* sv, buffer_document_state* buf) {
  return tm_new<edit_main_rep> (sv, buf);
}

#ifdef NO_FAST_ALLOC
template<> void
tm_delete<editor_rep> (editor_rep* ptr) {
  if (ptr == NULL) return;
  delete ptr;
}
#else
template<> void
tm_delete<editor_rep> (editor_rep* ptr) {
  if (ptr == NULL) return;
  void *mem= ptr->derived_this ();
  ptr -> ~editor_rep ();
  fast_delete (mem);
}
#endif

/******************************************************************************
* Properties
******************************************************************************/

void
edit_main_rep::set_property (scheme_tree what, scheme_tree val) {
  props (what)= val;
}

void
edit_main_rep::set_bool_property (string what, bool val) {
  props (what)= (val? string ("true"): string ("false"));
}

void
edit_main_rep::set_int_property (string what, int val) {
  props (what)= as_tree (val);
}

void
edit_main_rep::set_string_property (string what, string val) {
  props (what)= val;
}

scheme_tree
edit_main_rep::get_property (scheme_tree what) {
  return props [what];
}

bool
edit_main_rep::get_bool_property (string what) {
  return as_bool (props [what]);
}

int
edit_main_rep::get_int_property (string what) {
  return as_int (props [what]);
}

string
edit_main_rep::get_string_property (string what) {
  return as_string (props [what]);
}

/******************************************************************************
* Global routines
******************************************************************************/

void
edit_main_rep::clear_buffer () {
  assign (rp, tree (DOCUMENT, tree ("")));
}

void
edit_main_rep::new_window () {
}

void
edit_main_rep::clone_window () {
}

void
edit_main_rep::tex_buffer () {
}

url
edit_main_rep::get_name () {
  return buf->name;
}

void
edit_main_rep::focus_on_this_editor () {
  (void) publish_ui (actor_command_kind::ui_focus_view);
}

void
edit_main_rep::notify_page_change () {
  if (ui_endpoint != nullptr && ui_viewport ().attached)
    (void) publish_ui (actor_command_kind::ui_invalidate_all);
}

string
edit_main_rep::get_metadata (string kind) {
  string var= "global-" * kind;
  string val= get_init_string (var);
  if (val != "") return val;
  const auto metadata= search_metadata (subtree (et, rp), kind, [this] (path source)
      -> std::shared_ptr<const athena::contracts::contract_scope> {
    const auto entry= editor_rep::cursor_context_at (rp * source * 0);
    return entry ? std::shared_ptr<const athena::contracts::contract_scope> (
      entry, &entry->contract_context ()) : nullptr;
  });
  val= metadata ? *metadata : string ("");
  if (val != "") return val;
  if (kind == "title") return as_string (tail (get_name ()));
#ifndef OS_MINGW
  if (kind == "author" &&
      !is_none (resolve_in_path ("finger")) &&
      !is_none (resolve_in_path ("sed"))) {
    string val= var_eval_system ("finger `whoami` | sed -e '/Name/!d' -e 's/.*Name: //'");
    if (N(val) > 1) return val;
  }
#endif
  return "";
}

/******************************************************************************
* Printing
******************************************************************************/

string printing_dpi ("600");
string printing_on ("a4");

int
edit_main_rep::nr_pages () {
  string medium = env->get_string (PAGE_MEDIUM);
  if (medium == "paper" || medium == "slideshow") return N (eb[0]);
  typeset_prepare ();
  env->write (PAGE_MEDIUM, "paper");
  box the_box= typeset_as_document (env, subtree (et, rp), reverse (rp));
  env->write (PAGE_MEDIUM, medium);
  return N (the_box[0]);
}

box
edit_main_rep::layout_print_document (bool& conform, int first_page) {
  athena::node_reference::export_node_destination_scope destinations;
  string medium = env->get_string (PAGE_MEDIUM);
  if (conform && (medium != "paper")) conform= false;
    // FIXME: better command for conform printing

  // Set environment variables for printing

  // Reuse this editor's prepared preamble. Rebuilding it here invalidates
  // the screen typesetter's cursor checkpoints without scheduling a screen
  // layout, leaving cursor rendering unavailable after preview/export.
  typeset_prepare ();
  if (first_page >= 0) {
    env->write (PAGE_FIRST, as_string (first_page));
    env->style_init_env ();
  }
  env->write (DPI, printing_dpi);
  env->write (PAGE_SHOW_HF, "true");
  env->write (PAGE_SCREEN_MARGIN, "false");
  env->write (PAGE_BORDER, "none");
  if (is_func (env->read (BG_COLOR), _PATTERN))
    env->write (BG_COLOR, env->exec (env->read (BG_COLOR)));
  if (!conform) {
    env->write (PAGE_MEDIUM, medium == "slideshow" ? "slideshow" : "paper");
    env->write (PAGE_PRINTED, "true");
    if (medium == "slideshow") env->write ("slide-playback", "true");
  }
  if (athena::pdf::option ("plain-color-mode") == "on")
    env->write ("print-plain-colors", "true");
  if (athena::pdf::option ("texmacs->pdf:white background",
        get_preference ("texmacs->pdf:white background", "white")) == "editor") {
    env->write (BG_COLOR, effective_document_background (env->read (BG_COLOR)));
    env->write ("print-white-background", effective_document_background ("white"));
  }

  // Typeset pages for printing

  return typeset_as_document (env, subtree (et, rp), reverse (rp));
}

void
edit_main_rep::probe_print_references () {
  if (!athena::node_reference::current_export_references ())
    throw std::logic_error ("Reference probing requires a frozen export scope");
  athena::node_reference::verify_export_origin ();
  bool conform= false;
  // Layout writes derived labels, auxiliary records and attachments. A probe
  // must not mutate the source revision that the coordinator just captured.
  auto detached= [] (hashmap<string,tree> values) {
    hashmap<string,tree> result (UNINIT);
    iterator<string> keys= iterate (values);
    while (keys->busy ()) {
      const string key= keys->next ();
      result (key)= copy (values[key]);
    }
    return result;
  };
  const auto refs= get_ref (), attachments= get_att ();
  const auto probe_refs= detached (refs), probe_att= detached (attachments);
  set_ref (probe_refs); set_att (probe_att);
  auto restore= [&] { set_ref (refs); set_att (attachments); typeset_prepare (); };
  try { (void) layout_print_document (conform); }
  catch (...) { restore (); throw; }
  restore ();
}

void
edit_main_rep::print_doc (url name, bool conform, int first, int last) {
  if (suffix (name) == "ps" || suffix (name) == "eps")
    throw std::runtime_error ("PostScript export is not supported; use PDF");
  athena::node_reference::verify_export_origin ();
  athena::node_reference::export_reference_scope references;
  box the_box= layout_print_document (conform);

  references.require_ready ();

  print_box (name, the_box, conform, first, last);
}

int
edit_main_rep::print_doc_numbered (url name, int first_page,
  std::function<void(string, int, double, double)> destination_observer,
  bool defer_node_links) {
  athena::node_reference::verify_export_origin ();
  athena::node_reference::export_reference_scope references;
  bool conform= false;
  box pages= layout_print_document (conform, first_page);
  references.require_ready ();
  const int next_page= as_int (env->read (PAGE_NR)) + 1;
  print_box (name, pages, conform, 1, N (pages[0]),
             std::move (destination_observer), defer_node_links);
  return next_page;
}

namespace {
struct print_frame {
  int page, step, completed;
};

struct sheet_layout {
  double width, height, top, footer_top= 0, cell_w= 0, cell_h= 0;
  int columns= 1, rows= 1;
  box header, footer;
};

tree sheet_fragment (const char* key) {
  string xml= athena::pdf::option (key);
  return xml == "" ? tree ("") : conversion_read_fragment (xml);
}

box sheet_text (edit_env env, tree content, double width, int number) {
  tree t (WITH);
  t << tree (PAR_COLUMNS) << tree ("1")
    << tree (PAR_LEFT) << tree ("0tmpt") << tree (PAR_RIGHT) << tree ("0tmpt")
    << tree (PAR_FIRST) << tree ("0tmpt")
    << tree (FONT_BASE_SIZE) << tree ("10") << tree (FONT_SIZE) << tree ("1")
    << tree (COLOR) << tree ("black");
  if (width > 0) {
    t << tree (PAR_WIDTH) << tree (as_string (SI (width)) * "tmpt")
      << tree (PAGE_NR) << tree (as_string (number))
      << tree (PAGE_THE_PAGE) << tree (MACRO, compound ("page-nr"))
      << tree (PARA, content);
  }
  else t << content;
  return typeset_as_concat (env, t, decorate ());
}

struct sheet_settings {
  double mm;
  int count= as_int (athena::pdf::option ("sheet-count", "1"));
  bool vertical= athena::pdf::option ("sheet-order") == "vertical";
  bool numbers= athena::pdf::option ("sheet-numbers") == "on";
  string orientation= athena::pdf::option ("sheet-orientation", "match");
  double width= mm * as_double (athena::pdf::option ("sheet-width-mm", "0"));
  double height= mm * as_double (athena::pdf::option ("sheet-height-mm", "0"));
  double margin= mm * as_double (athena::pdf::option ("sheet-margin-mm", "0"));
  double gap= mm * as_double (athena::pdf::option ("sheet-gap-mm", "0"));
  tree header= sheet_fragment ("sheet-header"), footer= sheet_fragment ("sheet-footer");
  double gutter= 0;

  sheet_layout plan (edit_env env, int number, double w, double h) const {
    sheet_layout s {width ? width : w, height ? height : h, margin};
    const bool landscape= orientation == "match" ? w > h : orientation == "landscape";
    if ((s.width > s.height) != landscape) std::swap (s.width, s.height);
    const double usable= s.width - 2 * margin;
    if (usable <= 0) throw std::runtime_error ("PDF margins exceed the paper width");
    double bottom= s.height - margin;
    if (header != "") {
      s.header= sheet_text (env, header, usable, number);
      s.top+= s.header->h () + 2 * mm;
    }
    if (footer != "") {
      s.footer= sheet_text (env, footer, usable, number);
      s.footer_top= bottom - s.footer->h ();
      bottom= s.footer_top - 2 * mm;
    }
    // Pick the grid that gives the largest undistorted page on this stock.
    double best= 0;
    for (int cols= 1; cols <= count; ++cols) {
      if (count % cols) continue;
      const int rows= count / cols;
      double cw= (usable - (cols-1)*gap) / cols;
      double ch= (bottom - s.top - (rows-1)*gap) / rows;
      double fit= std::min ((cw-gutter)/w, ch/h);
      if (fit <= best) continue;
      best= fit;
      s.columns= cols; s.rows= rows;
      s.cell_w= cw; s.cell_h= ch;
    }
    if (best == 0)
      throw std::runtime_error ("No room for PDF pages: reduce margins, spacing or header/footer size");
    return s;
  }
};

void draw_sheet_text (renderer ren, box b, double left, double top) {
  rectangles rs;
  b->redraw (ren, path (0), rs, SI (left) - b->x1, -SI (top) - b->y2);
}

// Box paths are reversed. A hidden object's inverse path is a suffix of
// every descendant's path, including the separately painted block fills.
std::function<bool (const path&)>
frame_visibility (const athena::slides::motion::page& motion, const QTMSlideTimeline& timeline,
                  int completed) {
  const auto states= timeline.objectsAfterFrame (completed);
  hashset<path> hidden;
  for (size_t i=0; i<states.size (); ++i) {
    if (states[i].opacity > 0) continue;
    path inverse;
    for (int n: motion.objects[i].source_path) inverse= path (n,inverse);
    hidden->insert (inverse);
  }
  if (N(hidden) == 0) return {};
  return [hidden] (path p) mutable {
    for (; !is_nil (p); p= p->next)
      if (hidden->contains (p)) return false;
    return true;
  };
}
}

void
edit_main_rep::print_box (url name, box the_box, bool conform, int first, int last,
  std::function<void(string, int, double, double)> destination_observer,
  bool defer_node_links) {

  // Determine parameters for printer

  string page_type = env->page_real_type;
  double w         = env->page_real_width;
  double h         = env->page_real_height;
  double cm        = env->as_real_length (string ("1cm"));
  bool   landsc    = env->page_landscape;
  int    dpi       = as_int (printing_dpi);
  int    start     = max (0, first-1);
  int    end       = min (N(the_box[0]), last);
  const bool slides= env->get_string (PAGE_MEDIUM) == "slideshow";
  std::vector<playback_step> steps;
  std::vector<std::shared_ptr<QTMSlideScene>> scenes;
  std::vector<print_frame> frames;
  if (slides) {
    const athena::slides::deck_structure deck (subtree (et,rp));
    steps= layout_playback_steps (env,deck);
    for (tree page: athena::slides::source_pages (subtree (et,rp)).pages) {
      auto scene= std::make_shared<QTMSlideScene> ();
      scene->motion= athena::slides::motion::describe (page,reverse (obtain_ip (page)));
      scenes.push_back (std::move (scene));
    }
  }
  // Keep page selections and printed folios in source-page coordinates.
  int step= 0;
  for (int i=0; i<end; ++i) {
    while (step < int (steps.size ()) && steps[step].slide == i) {
      if (i >= start && !is_nil (steps[step].title)) frames.push_back ({i,step,-1});
      ++step;
    }
    if (i < start) continue;
    const int events= i < int (scenes.size ()) ? int (scenes[i]->motion.frames.size ()) : 0;
    for (int n=0; n<=events; ++n) frames.push_back ({i,-1,n});
  }
  const int pages= int (frames.size ());
  if (conform) {
    page_type= "user";
    SI bw= the_box[0][0]->w();
    SI bh= the_box[0][0]->h();
    string bws= as_string (bw) * "tmpt";
    string bhs= as_string (bh) * "tmpt";
    w= env->as_length (bws);
    h= env->as_length (bhs);
  }

  // Validate the sheet geometry before opening the destination file.
  sheet_settings settings {cm/10};
  std::vector<box> labels;
  if (settings.numbers)
    for (int f=0; f<pages; ++f) {
      labels.push_back (sheet_text (env, as_string (f+1), 0, 0));
      settings.gutter= std::max (settings.gutter, labels.back ()->w () + 2*settings.mm);
    }
  std::vector<sheet_layout> sheets;
  for (int f=0; f<pages; f+=settings.count) {
    box page= the_box[0][frames[f].page];
    sheets.push_back (settings.plan (env, int (sheets.size ())+1,
                                    slides ? page->w () : w, slides ? page->h () : h));
  }
  if (sheets.empty ()) return;
  renderer ren= printer (name, dpi, int (sheets.size ()), page_type, landsc,
                        sheets.front ().width/cm, sheets.front ().height/cm);
  if (!defer_node_links) {
    hashmap<string,tree> destinations (UNINIT);
    for (int i=start; i<end; ++i)
      the_box[0][i]->collect_page_numbers (destinations, "?");
    pdf_hummus_set_link_resolver (ren, [destinations] (string target) {
      return athena::node_reference::export_node_link (target, destinations);
    });
  }
  pdf_hummus_set_destination_observer (ren, std::move (destination_observer));

  if (ren->is_started ()) {
    ren->set_metadata ("title", get_metadata ("title"));
    ren->set_metadata ("author", get_metadata ("author"));
    ren->set_metadata ("subject", get_metadata ("subject"));
    std::unique_ptr<QTMSlideTimeline> timeline;
    for (int f=0; f<pages; ++f) {
      const auto [i,cover,completed]= frames[f];
      if (slides) {
        w= the_box[0][i]->w ();
        h= the_box[0][i]->h ();
      }
      const auto& s= sheets[f / settings.count];
      const int slot= f % settings.count;
      if (slot == 0) {
        if (f) ren->next_page ();
        if (slides) pdf_hummus_set_page_size (ren, s.width/cm, s.height/cm);
        if (!is_nil (s.header)) draw_sheet_text (ren, s.header, settings.margin, settings.margin);
        if (!is_nil (s.footer)) draw_sheet_text (ren, s.footer, settings.margin, s.footer_top);
      }
      const int col= settings.vertical ? slot/s.rows : slot%s.columns;
      const int row= settings.vertical ? slot%s.rows : slot/s.columns;
      const double inner= s.cell_w - settings.gutter;
      const double fit= std::min (inner/w, s.cell_h/h);
      const double x= settings.margin + col*(s.cell_w+settings.gap) +
                      settings.gutter + (inner-w*fit)/2;
      const double y= s.top + row*(s.cell_h+settings.gap) + (s.cell_h-h*fit)/2;
      if (settings.numbers)
        draw_sheet_text (ren, labels[f], x-2*settings.mm-labels[f]->w (), y);
      const bool placed= fit != 1 || x != 0 || y != 0;
      if (placed) {
        ren->set_transformation (scaling (fit, point (x, -y)));
        ren->clip (0, -SI (h), SI (w), 0);
      }
      tree bg= env->read (BG_COLOR);
      ren->set_background (bg);
      if (bg != "white" && bg != "#ffffff")
        ren->clear_pattern (0, (SI) -h, (SI) w, 0);

      the_box[0]->sx(i)= 0;
      the_box[0]->sy(i)= 0;
      if (cover >= 0) {
        ren->anchor (athena::slides::deck_structure::division_target (cover),0,-h,w,0);
        qtm_print_slide_cover (*this,ren,the_box[0][i],steps[cover].title,
                               steps[cover].tint,bg,scenes[i]->motion);
      }
      else {
        if (i < int (scenes.size ()) && !scenes[i]->motion.objects.empty ()) {
          if (!completed) timeline= std::make_unique<QTMSlideTimeline> (scenes[i]);
          ren->source_visible= frame_visibility (scenes[i]->motion,*timeline,completed);
        }
        rectangles rs;
        the_box[0][i]->redraw (ren, path (0), rs);
        ren->source_visible= {};
      }
      if (placed) {
        ren->unclip ();
        ren->reset_transformation ();
      }
    }
  }
  tm_delete (ren);

}

void
edit_main_rep::print_to_file (url name, string first, string last) {
  bool wait= suffix (name) == "pdf";
  if (wait)
    system_wait ("Exporting PDF", as_string (tail (name)));
  try {
    print_doc (name, false, as_int (first), as_int (last));
  }
  catch (...) {
    if (wait) system_wait ("");
    throw;
  }
  if (wait) system_wait ("");
}

void
edit_main_rep::print_buffer (string first, string last) {
  url target;
  target= url_temp (".pdf");
  print_doc (target, false, as_int (first), as_int (last));
  system (get_printing_cmd (), target);  // Send the document to the printer
  set_message ("Done printing", "print buffer");
  ::remove (target);
}

array<SI>
edit_main_rep::print_snippet (url name, tree t, bool conserve_preamble) {
  if (suffix (name) == "ps" || suffix (name) == "eps")
    throw std::runtime_error ("PostScript export is not supported; use PDF or SVG");
  athena::node_reference::verify_export_origin ();
  athena::node_reference::export_reference_scope references;
  athena::node_reference::export_node_destination_scope destinations_scope;
  tree buft= subtree (et, rp);
  if (conserve_preamble)
    if (is_document (buft) && is_compound (buft[0], "hide-preamble"))
      t= tree (SURROUND, buft[0], "", t);

  string s= suffix (name);
  bool bitmap=
    (s == "png" || s == "jpg" || s == "jpeg" || s == "tif" || s == "tiff");
  bool pdf= s == "pdf";

  typeset_prepare ();
  int dpi= as_int (printing_dpi);
  tree old_dpi= env->read (DPI);
  tree old_printed= env->read (PAGE_PRINTED);
  env->write (DPI, printing_dpi);
  env->write (PAGE_PRINTED, "true");
  env->style_init_env ();
  env->update ();
  box b= typeset_as_box (env, t, path ());
  env->write (DPI, old_dpi);
  env->write (PAGE_PRINTED, old_printed);
  env->style_init_env ();
  env->update ();

  references.require_ready ();
  hashmap<string,tree> destinations (UNINIT);
  b->collect_page_numbers (destinations, "?");
  auto resolve_link= [destinations] (string target) {
    return athena::node_reference::export_node_link (target, destinations);
  };
  if (b->x4 - b->x3 >= 5*PIXEL && b->y4 - b->y3 >= 5*PIXEL) {
    if (bitmap) make_raster_image (name, b, 5.0);
    else if (pdf) make_eps (name, b, dpi, resolve_link);
    else {
      url temp= url_temp (".pdf");
      make_eps (temp, b, dpi, resolve_link);
      try {
        if (!conversion_image_file (temp, name))
          throw std::runtime_error ("No native image conversion route for snippet output");
      }
      catch (...) { ::remove (temp); throw; }
      ::remove (temp);
    }
  }
  array<SI> a;
  a << b->x3 << b->y3 << b->x4 << b->y4 << b->x1 << b->y1 << b->x2 << b->y2;
  a << ((SI) env->get_int (FONT_BASE_SIZE)) << ((SI) dpi);
  return a;
}

bool
edit_main_rep::graphics_file_to_clipboard (url name) {
#ifdef QTTEXMACS
  the_gui->put_graphics_on_clipboard (name);
  return true;
#else 
  return false;
#endif
}

tree
edit_main_rep::the_line () {
  path p= search_parent_upwards (DOCUMENT);
  return copy (subtree (et, p));
}

tree
edit_main_rep::the_root () {
  return et;
}

tree
edit_main_rep::the_buffer () {
  return subtree (et, rp);
}

bool
edit_main_rep::test_subtree (path p) {
  return has_subtree (et, p);
}

tree
edit_main_rep::the_subtree (path p) {
  return subtree (et, p);
}

path
edit_main_rep::the_buffer_path () {
  return copy (rp);
}

path
edit_main_rep::the_path () {
  return copy (tp);
}

path
edit_main_rep::the_shifted_path () {
  path result= tp;
  const auto context= editor_rep::cursor_context_at (tp);
  if (context) with_admitted_navigation (*context, [&] (const cursor_navigation& navigation) {
    result= rp * navigation.shift (subtree (et, rp), tp / rp, 1);
  });
  return result;
}

void
edit_main_rep::show_selection () {
  selection sel; selection_get (sel);
  cout << "physical  selection: " << cur_sel << "\n";
  cout << "logical   selection: " << sel->start << " --- " << sel->end << "\n";
}

void
edit_main_rep::edit_special () {
}
