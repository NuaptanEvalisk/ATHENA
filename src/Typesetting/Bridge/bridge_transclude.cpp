/******************************************************************************
* MODULE     : bridge_transclude.cpp
* DESCRIPTION: Bridge for vault transclusions
* COPYRIGHT  : (C) 2026
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Typesetting/Bridge/bridge.hpp"
#include "Document/NodeContracts/editing_query.hpp"
#include "Domains/Artifacts/artifact_radioactive_links.hpp"
#include "Domains/References/transclusion_cache.hpp"
#include "Domains/References/node_reference.hpp"
#include <optional>

static thread_local array<string> active_transclusion_bridges;

static tree
transclusion_error_tree (tree t, string message) {
  string hint= N(t) > 1 ? as_string (t[1]) : string ("");
  return tree (WITH, "color", "red",
               tree (CONCAT, "Broken Transclusion: " * message *
                     " (" * hint * ")."));
}

struct TranscludeBridgeCycleLock {
  bool ok;
  TranscludeBridgeCycleLock (string uuid) {
    ok= true;
    for (int i=0; i<N(active_transclusion_bridges); i++)
      if (active_transclusion_bridges[i] == uuid) ok= false;
    if (ok) active_transclusion_bridges << uuid;
  }
  ~TranscludeBridgeCycleLock () {
    if (ok) {
      int n= N(active_transclusion_bridges);
      if (n > 0) {
        array<string> next;
        for (int i=0; i<n-1; i++) next << active_transclusion_bridges[i];
        active_transclusion_bridges= next;
      }
    }
  }
};

static tree
resolve_transclusion_tree (tree t, string* cache_key) {
  if (N(t) != 4)
    return transclusion_error_tree (t, "Malformed transclusion");

  return athena_resolve_transclusion_display (t, cache_key);
}

class bridge_transclude_rep: public bridge_rep {
protected:
  tree   bt;
  tree   resolved;
  string resolved_key;
  athena::node_location::snapshot resolved_snapshot;
  bool   has_resolved;
  bridge body;

public:
  bridge_transclude_rep (typesetter ttt, tree st, path ip);
  void initialize (tree body_t);

  void notify_assign (path p, tree u) override;
  bool notify_macro  (int type, string var, int l, path p, tree u) override;
  void notify_change () override;
  bool refresh_radioactive_children () override {
    return !is_nil (body) && body->refresh_radioactive_links ();
  }

  void my_typeset (int desired_status) override;
};

bridge_transclude_rep::bridge_transclude_rep (typesetter ttt, tree st,
                                              path ip):
  bridge_rep (ttt, st, ip), has_resolved (false) {}

void
bridge_transclude_rep::initialize (tree body_t) {
  if (is_nil (body)) body= make_bridge (ttt, attach_right (body_t, ip));
  else replace_bridge (body, path (), bt, attach_right (body_t, ip));
  bt= copy (body_t);
}

bridge
bridge_transclude (typesetter ttt, tree st, path ip) {
  return tm_new<bridge_transclude_rep> (ttt, st, ip);
}

/******************************************************************************
* Event notification
******************************************************************************/

void
bridge_transclude_rep::notify_assign (path p, tree u) {
  status= CORRUPTED;
  st= substitute (st, p, u);
  resolved= tree ();
  resolved_key= "";
  resolved_snapshot.reset ();
  has_resolved= false;
}

bool
bridge_transclude_rep::notify_macro (int tp, string var, int l, path p,
                                     tree u) {
  (void) tp; (void) var; (void) l; (void) p; (void) u;
  return false;
}

void
bridge_transclude_rep::notify_change () {
  status= CORRUPTED;
}

/******************************************************************************
* Typesetting
******************************************************************************/

void
bridge_transclude_rep::my_typeset (int desired_status) {
  string next_key;
  athena::node_location::snapshot next_snapshot;
  tree next;
  std::optional<TranscludeBridgeCycleLock> cycle;
  if (athena::node_reference::canonical (st)) {
    try {
      namespace ref= athena::node_reference;
      const auto current= ref::get (ref::targets (st), ref::ancestry (env->read (ref::ancestry_variable)));
      next_snapshot= current.snapshot;
      next= ref::display (current);
      next_key= "node:" * as_string (static_cast<long long> (current.revision));
    }
    catch (const std::exception& e) { next= tree (DOCUMENT, tree (e.what ())); }
  }
  else {
    if (N(st) == 4) cycle.emplace (as_string (st[0]));
    if (cycle && !cycle->ok) next= transclusion_error_tree (st, "Cyclic transclusion detected");
    else next= resolve_transclusion_tree (st, &next_key);
  }
  if (resolved_key != next_key || resolved_snapshot != next_snapshot || !has_resolved) {
    resolved=
      athena_artifact_radioactive_suppress_definitions (next);
    resolved_key= next_key;
    resolved_snapshot= std::move (next_snapshot);
    has_resolved= true;
  }
  initialize (env->rewrite (resolved));
  if (!athena::contracts::editing_query {env->contract_state.contracts}.child_enforcing (st))
    ttt->insert_marker (st, ip);
  tree old_radioactive_scope= env->local_begin (
    "athena-radioactive-links-in-transclusion", "true");
  tree old_prooftrack_scope= env->local_begin ("prooftrack-transclusion", "true");
  body->typeset (desired_status);
  env->local_end ("prooftrack-transclusion", old_prooftrack_scope);
  env->local_end ("athena-radioactive-links-in-transclusion",
                  old_radioactive_scope);
}
