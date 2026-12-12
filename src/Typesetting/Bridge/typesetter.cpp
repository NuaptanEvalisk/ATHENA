
/******************************************************************************
* MODULE     : typesetter.hpp
* DESCRIPTION: Implementation of the main TeXmacs typesetting routines
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Typesetting/Bridge/impl_typesetter.hpp"
#include "Typesetting/Concat/text_preparation.hpp"
#include "iterator.hpp"
#include "tm_timer.hpp"
#include "Typesetting/Env/local_environment.hpp"
#include "Core/Abstractions/exception_recovery.hpp"
#include "Document/State/directory_session.hpp"
#include "Document/Model/slide_outline.hpp"
#include <memory>
#include <stdexcept>
#include <algorithm>

namespace {
thread_local typesetting_recovery* active_recovery= nullptr;
}

typesetting_recovery::typesetting_recovery (
    edit_env_rep& env, tree document, path ip,
    std::vector<typesetting_failure>& records):
  previous (active_recovery), owner (env), source (document),
  root (reverse (ip)), failures (records) {
  std::erase_if (failures, [&] (const typesetting_failure& failure) {
    const path p= reverse (failure.address);
    return !(root <= p) || !has_subtree (source, p / root) ||
      subtree (source, p / root) != failure.source;
  });
  active_recovery= this;
}

typesetting_recovery::~typesetting_recovery () { active_recovery= previous; }

typesetting_recovery*
typesetting_recovery::active (edit_env_rep& env) {
  return active_recovery && &active_recovery->owner == &env ? active_recovery : nullptr;
}

const typesetting_failure*
typesetting_recovery::lookup (tree t, path ip) const {
  for (const auto& failure: failures)
    if (failure.address == ip && failure.source == t) return &failure;
  return nullptr;
}

void
typesetting_recovery::record (tree t, path ip, string message) {
  if (captured || !is_accessible (ip) || lookup (t, ip)) return;
  const path p= reverse (ip);
  // Expanded decoration is not a source node. Let its enclosing source
  // operation claim the failure instead of hiding an unrelated occurrence.
  if (!(root <= p) || !has_subtree (source, p / root) ||
      subtree (source, p / root) != t) return;
  failures.push_back ({ip, copy (t), message});
  captured= true;
  std_error << "Local typesetting failure at " << p << ": " << message << "\n";
}

bool typesetting_recovery::take_failure () {
  const bool result= captured;
  captured= false;
  return result;
}

void
record_typesetting_failure (edit_env env, tree t, path ip, string message) {
  if (auto* recovery= typesetting_recovery::active (*env.operator-> ()))
    recovery->record (t, ip, message);
}

const typesetting_failure*
failed_typesetting_node (edit_env env, tree t, path ip) {
  if (auto* recovery= typesetting_recovery::active (*env.operator-> ()))
    return recovery->lookup (t, ip);
  return nullptr;
}

box
typesetting_failure_box (edit_env env, tree t, path ip) {
  string label= "Layout error: " * (is_atomic (t) ? string ("text") : as_string (L(t)));
  box text= text_box (decorate (ip), 0, label, env->fn,
                     pencil (named_color ("#b3261e")));
  return macro_box (ip, text);
}

/******************************************************************************
* Constructor and destructor
******************************************************************************/

typesetter_rep::typesetter_rep (edit_env& env2, tree et, path ip):
  env (env2), old_patch (UNINIT), screen_tree (false),
  progressive (false), progressive_pending (false),
  progressive_initial (false), progressive_advance (true),
  progressive_root_active (false),
  progressive_required (0),
  progressive_budget_ms (0), progressive_deadline_ms (0),
  progressive_pending_generation (0)
{
  paper= (env->get_string (PAGE_MEDIUM) == "paper" ||
          env->get_string (PAGE_MEDIUM) == "slideshow");
  br= make_bridge (this, et, ip);
  x1= y1= x2= y2=0;
}

typesetter
new_typesetter (edit_env& env, tree et, path ip) {
  return tm_new<typesetter_rep> (env, et, ip);
}

void
delete_typesetter (typesetter ttt) {
  tm_delete (ttt);
}

bool
refresh_radioactive_links (typesetter ttt) {
  ttt->radioactive_decorations_changed= false;
  const std::uint64_t revision= athena_artifact_radioactive_revision ();
  const auto completed= athena_artifact_radioactive_async_completion_epoch ();
  if (ttt->radioactive_refresh_revision == revision &&
      ttt->radioactive_completion_revision == completed) return false;
  const bool changed= ttt->br->refresh_radioactive_links ();
  // Do not acknowledge a newer index published during the traversal.
  ttt->radioactive_refresh_revision= revision;
  ttt->radioactive_completion_revision= completed;
  return changed;
}

/******************************************************************************
* Output flux
******************************************************************************/

void
typesetter_rep::insert_stack (array<page_item> l2, stack_border sb2) {
  merge_stack (l, sb, l2, sb2);
}

void
typesetter_rep::insert_parunit (tree t, path ip) {
  insert_paragraph (t, ip);
}

void
typesetter_rep::insert_paragraph (tree t, path ip) {
  // cout << "Typesetting " << t << ", " << ip << "\n";
  stack_border     temp_sb;
  array<page_item> temp_l= typeset_stack (env, t, ip, a, b, temp_sb);
  insert_stack (temp_l, temp_sb);

  /*
  int i, n= N(temp_l);
  for (i=0; i<n; i++)
    cout << i << ", "
	 << temp_l[i]->b->find_lip () << ", "
	 << temp_l[i]->b->find_rip () << ",\t"
	 << temp_l[i]->b << "\n";
  */
}

void
typesetter_rep::insert_surround  (array<line_item> a2, array<line_item> b2) {
  a << a2;
  array<line_item> temp_b= b;
  b= copy (b2);
  b << temp_b;
}

void
typesetter_rep::insert_marker (tree st, path ip) {
  (void) st;
  // if (!is_multi_paragraph (st)) {
  array<line_item> a2= typeset_marker (env, descend (ip, 0));
  array<line_item> b2= typeset_marker (env, descend (ip, 1));
  insert_surround (a2, b2);
  // }
}

void
typesetter_rep::local_start (array<page_item>& prev_l, stack_border& prev_sb) {
  prev_l   = l;
  prev_sb  = sb;
  l        = array<page_item> ();
  sb       = stack_border ();
}

void
typesetter_rep::local_end (array<page_item>& prev_l, stack_border& prev_sb) {
  array<page_item> temp_l   = l;
  stack_border     temp_sb  = sb;
  l        = prev_l;
  sb       = prev_sb;
  prev_l   = temp_l;
  prev_sb  = temp_sb;
}

/******************************************************************************
* Main typesetting routines
******************************************************************************/

static rectangles
requires_update (rectangles log) {
  rectangles rs;
  while (!is_nil (log)) {
    rectangle r1= log->item;
    rectangle r2= log->next->item;
    if (r1 == rectangle (0, 0, 0, 0)) rs= rectangles (r2, rs);
    else if (r2 == rectangle (0, 0, 0, 0)) rs= rectangles (r1, rs);
    else if (r1 != r2) rs= rectangles (r1, rectangles (r2, rs));
    log= log->next->next;
  }
  return reverse (rs);
}

void
typesetter_rep::determine_page_references (box b) {
  hashmap<string,tree> h ("?");
  b->collect_page_numbers (h, "?");
  iterator<string> it= iterate (h);
  while (it->busy()) {
    string var= it->next ();
    tree   val= copy (h[var]);
    tree   old= env->local_ref [var];
    tree   old_page= tree (UNINIT);
    if (is_func (old, TUPLE, 2) || is_func (old, TUPLE, 3))
      old_page= old[1];
    else if (old != tree (UNINIT))
      old_page= "?";
    if (old_page != val)
      env->page_refs_changed= true;
    if (is_func (old, TUPLE, 2))
      env->local_ref (var)= tuple (old[0], val);
    else if (is_func (old, TUPLE, 3))
      env->local_ref (var)= tuple (old[0], val, old[2]);
    else env->local_ref (var)= tuple (old, val);
    env->touched (var)= true;
  }
}

box
typesetter_rep::typeset () {
  tm_exception_recovery_scope recoverable;
  const tree source= br->st;
  const path source_path= br->ip;
  typesetting_recovery recovery (*env.operator-> (), source, source_path, layout_failures);
  while (true) {
    evaluation_environment_transaction execution (*env.operator-> ());
    auto base= std::make_shared<const evaluation_environment_checkpoint> (*env.operator-> ());
    evaluation_context_capture contexts (*env.operator-> (), *base, execution_replays);
    try {
      box result= typeset_pass ();
      execution.commit ();
      execution_base= std::move (base);
      execution_contexts= contexts.contexts ();
      contexts.commit_replays ();
      return result;
    }
    catch (...) {
      execution.rollback ();
      execution_base.reset ();
      execution_contexts= {};
      // Discard every partial bridge and effect before retrying. Each retry
      // quarantines a new source node, never re-executing the same failure.
      br= make_bridge (this, source, source_path);
      old_patch= hashmap<string,tree> (UNINIT);
      l= array<page_item> ();
      sb= stack_border ();
      a= array<line_item> ();
      b= array<line_item> ();
      env->complete= false;
      env->page_refs_changed= false;
      progressive_pending= false;
      progressive_root_active= false;
      if (!recovery.take_failure ()) throw;
      the_exception= "";
    }
  }
}

box
typesetter_rep::typeset_pass () {
  text_preparation_scope prepared_text;
  old_patch= hashmap<string,tree> (UNINIT);
  l        = array<page_item> ();
  sb       = stack_border ();
  a        = array<line_item> ();
  b        = array<line_item> ();
  paper    = (env->get_string (PAGE_MEDIUM) == "paper" ||
              env->get_string (PAGE_MEDIUM) == "slideshow");
  progressive_root_active= false;
  // Actual unfinished document bridges set this while typesetting this pass.
  progressive_pending= false;
  progressive_initial= false;
  progressive_deadline_ms= texmacs_time () + progressive_budget_ms;

  // Test whether we are doing a complete typesetting
  env->complete= br->my_typeset_will_be_complete ();
  tree st= br->st;
  if (env->get_string (PAGE_MEDIUM) == "slideshow") {
    const athena::slides::deck_structure deck (st);
    const tree entries= deck.outline (env->provides ("slide-playback") &&
                                      env->read ("slide-playback") == "true");
    env->write ("slide-outline-entries", entries);
    if (slide_outline_entries != entries) {
      if (slide_outline_entries != tree (UNINIT))
        for (const auto& row: deck.rows)
          if (athena::slides::kind (row.source) == "outline")
            br->notify_assign (row.where, row.source);
      slide_outline_entries= entries;
    }
  }
  int i= 0, n= N(st);
  if (is_compound (st[0], "show-preamble")) { i++; env->complete= false; }
  if (is_compound (st[0], "hide-preamble")) i++;
  for (; i<n && env->complete; i++) {
    if (is_compound (st[i], "hide-part")) env->complete= false;
    if (!is_compound (st[i], "show-part")) break;
  }

  // Typeset
  env->page_refs_changed= false;
  if (env->complete) {
    env->missing  = hashmap<string,tree> (UNINIT);
    env->redefined= array<tree> ();
    env->touched  = hashmap<string,bool> (false);
  }
  br->typeset (PROCESSED+ WANTED_PARAGRAPH);
  auto release_pager= [] (pager p) { tm_delete (p); };
  std::unique_ptr<pager_rep, decltype(release_pager)> ppp (
    tm_new<pager_rep> (br->ip, env, l), release_pager);
  box rb= ppp->make_pages ();
  if (env->complete && paper) determine_page_references (rb);
  // env->complete= false;  // moved to edit_typeset_rep::typeset
  return rb;
}

box
typesetter_rep::typeset (SI& x1b, SI& y1b, SI& x2b, SI& y2b) {
  x1= x1b; y1= y1b; x2=x2b; y2= y2b;
  box b= typeset ();
  // cout << "-------------------------------------------------------------\n";
  b->position_at (0, 0, change_log);
  *change_log= requires_update (*change_log);
  rectangle r (0, 0, 0, 0);
  if (!is_nil (*change_log)) r= least_upper_bound (*change_log);
  array<brush> new_bgs;
  array<rectangle> rs;
  b->collect_page_colors (new_bgs, rs);
  for (int i=0; i<min(N(old_bgs), N(new_bgs)); i++)
    if (new_bgs[i] != old_bgs[i])
      r= least_upper_bound (r, rs[i]);
  old_bgs= new_bgs;
  x1b= r->x1; y1b= r->y1; x2b= r->x2; y2b= r->y2;
  *change_log= rectangles ();
  return b;
}

/******************************************************************************
* Event notification
******************************************************************************/

void
notify_assign (typesetter ttt, path p, tree u) {
  ttt->execution_base.reset ();
  // cout << "Assign " << p << ", " << u << "\n";
  if (is_nil (p)) {
    // A structural edit can replace the outer DOCUMENT while leaving all
    // preceding paragraphs identical. Preserve the document bridge so it can
    // reuse its unchanged child bridges instead of rebuilding the whole page.
    if (is_func (ttt->br->st, DOCUMENT) && is_func (u, DOCUMENT))
      ttt->br->notify_assign (p, u);
    else ttt->br= make_bridge (ttt, u, ttt->br->ip);
  }
  else ttt->br->notify_assign (p, u);
}

void
notify_insert (typesetter ttt, path p, tree u) {
  ttt->execution_base.reset ();
  // cout << "Insert " << p << ", " << u << "\n";
  ttt->br->notify_insert (p, u);
}

void
notify_remove (typesetter ttt, path p, int nr) {
  ttt->execution_base.reset ();
  // cout << "Remove " << p << ", " << nr << "\n";
  ttt->br->notify_remove (p, nr);
}

void
notify_split (typesetter ttt, path p) {
  ttt->execution_base.reset ();
  // cout << "Split " << p << "\n";
  ttt->br->notify_split (p);
}

void
notify_join (typesetter ttt, path p) {
  ttt->execution_base.reset ();
  // cout << "Join " << p << "\n";
  ttt->br->notify_join (p);
}

void
notify_assign_node (typesetter ttt, path p, tree_label op) {
  ttt->execution_base.reset ();
  // cout << "Assign node " << p << ", " << as_string (op) << "\n";
  tree t= subtree (ttt->br->st, p);
  int i, n= N(t);
  tree r (op, n);
  for (i=0; i<n; i++) r[i]= t[i];
  if (is_nil (p)) ttt->br= make_bridge (ttt, r, ttt->br->ip);
  else ttt->br->notify_assign (p, r);
}

void
notify_insert_node (typesetter ttt, path p, tree t) {
  ttt->execution_base.reset ();
  // cout << "Insert node " << p << ", " << t << "\n";
  int i, pos= last_item (p), n= N(t);
  tree r (t, n+1);
  for (i=0; i<pos; i++) r[i]= t[i];
  r[pos]= subtree (ttt->br->st, path_up (p));
  for (i=pos; i<n; i++) r[i+1]= t[i];
  if (is_nil (path_up (p))) ttt->br= make_bridge (ttt, r, ttt->br->ip);
  else ttt->br->notify_assign (path_up (p), r);
}

void
notify_remove_node (typesetter ttt, path p) {
  ttt->execution_base.reset ();
  // cout << "Remove node " << p << "\n";
  tree t= subtree (ttt->br->st, p);
  if (is_nil (path_up (p))) ttt->br= make_bridge (ttt, t, ttt->br->ip);
  else ttt->br->notify_assign (path_up (p), t);
}

/******************************************************************************
* Getting environment variables and typesetting interface
******************************************************************************/

void
exec_until (typesetter ttt, path p) {
  ttt->br->exec_until (p);
}

box
typeset (typesetter ttt, SI& x1, SI& y1, SI& x2, SI& y2) {
  return ttt->typeset (x1, y1, x2, y2);
}

box
typeset_as_document (edit_env env, tree t, path ip) {
  box b;
  std::unique_ptr<athena::derived::directory_session> directories;
  for (int pass=0; pass<8; pass++) {
    temporary_environment_scope execution (*env.operator-> ());
    if (directories)
      for (const auto& [key, view]: directories->views ())
        env->write (string (key.data (), key.size ()), view);
    env->style_init_env ();
    env->update ();
    std::unique_ptr<typesetter_rep, decltype(&delete_typesetter)> ttt (
      new_typesetter (env, t, ip), delete_typesetter);
    b= ttt->typeset ();
    bool again= env->page_refs_changed;
    const auto contributions= ttt->br->auxiliary_contributions;
    if (!directories && contributions && contributions->has_directories) {
      string source;
      if (is_rooted (env->base_file_name, "default") ||
          is_rooted (env->base_file_name, "file"))
        source= as_system_string (env->base_file_name);
      directories= std::make_unique<athena::derived::directory_session> (
        std::filesystem::path (std::string (source.data (), N(source))),
        std::function<void()> ());
    }
    if (directories) {
      directories->submit (contributions, env->local_ref, again);
      again= directories->wait () || again;
    }
    if (!again) break;
    if (pass == 7) {
      if (env->get_string (PAGE_PRINTED) == "true")
        throw std::runtime_error ("Printed directories and page references did not stabilize");
      typeset_warning << "Directories and page references did not stabilize" << LF;
    }
  }
  return b;
}
