
/******************************************************************************
* MODULE     : tree_search.cpp
* DESCRIPTION: Searching inside trees
* COPYRIGHT  : (C) 2013  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Document/Tree/tree_search.hpp"
#include "analyze.hpp"
#include "boot.hpp"
#include "Document/Tree/cursor_navigation.hpp"
#include "Document/NodeContracts/builtin_contracts.hpp"
#include "Document/NodeContracts/native_fields.hpp"
#include "node_metadata.hpp"
#include "Document/Tree/math_tree_v3.hpp"
#include "unicode_text.hpp"

namespace {
class tree_search_request: private cursor_navigation {
  int search_max_hits;
  bool blank_match_flag, initial_match_flag, partial_match_flag;
  bool injective_match_flag, cascaded_match_flag;
  tree_label WILDCARD, SELECT_REGION;
  void merge (range_set&, range_set);
  cursor_navigation navigation (path) const;
  path source_start (tree, path) const;
  path source_end (tree, path) const;
  bool is_accessible_for_search (tree, int, path);
  bool match_atomic (athena::text::literal_search&, tree, int, int, int&, int&);
  bool match (tree, tree, path);
  bool match_cascaded (tree, tree, path);
  bool match_math_grid_row (tree, tree, path);
  bool search_concat (tree, tree, int, int, path, path, path&, path&);
  void search_string (range_set&, string, tree, path,
                      const std::function<bool()>& admit= {});
  void search_compound (range_set&, tree, tree, path);
  void search_concat (range_set&, tree, tree, path);
  void search_document (range_set&, tree, tree, path);
  void select_direct (range_set&, tree, tree, path);
  void select_cascaded (range_set&, tree, tree, path);
  bool select_math_grid (range_set&, tree, tree, path);
public:
  const athena::contracts::source_contract_preparation* preparation= nullptr;
  bool case_insensitive_match_flag;
  tree_search_request (athena::contracts::editing_query, int limit);
  bool contains_select_region (tree);
  void search_literal (range_set&, tree, tree, path, const std::function<bool()>&);
  void search (range_set&, tree, tree, path);
  void search (range_set&, tree, tree, path, path);
  void select (range_set&, tree, tree, path);
};

/******************************************************************************
* Initialization and useful subroutines
******************************************************************************/

tree_search_request::tree_search_request (athena::contracts::editing_query query, int limit):
  cursor_navigation (query), search_max_hits (limit) {
  WILDCARD= make_tree_label ("wildcard");
  SELECT_REGION= make_tree_label ("select-region");
  blank_match_flag=
    (get_user_preference ("allow-blank-match", "on") == "on");
  initial_match_flag=
    (get_user_preference ("allow-initial-match", "on") == "on");
  partial_match_flag=
    (get_user_preference ("allow-partial-match", "on") == "on");
  injective_match_flag=
    (get_user_preference ("allow-injective-match", "on") == "on");
  cascaded_match_flag=
    (get_user_preference ("allow-cascaded-match", "on") == "on");
  case_insensitive_match_flag=
    (get_user_preference ("case-insensitive-match", "off") == "on");
  
  if (get_user_preference ("search-and-replace", "on") == "on") {
    blank_match_flag=
      (get_user_preference ("allow-blank-replace", "off") == "on");
    initial_match_flag=
      (get_user_preference ("allow-initial-replace", "off") == "on");
    partial_match_flag=
      (get_user_preference ("allow-partial-replace", "off") == "on");
    injective_match_flag=
      (get_user_preference ("allow-injective-replace", "off") == "on");
  }
}

static std::string_view
search_bytes (const string& s) {
  return {s.data (), std::size_t (N(s))};
}

// A structured query may constrain typed source properties, but never the
// persistent UUID of the particular source object. In particular, the policy
// properties of native mathematical nodes are part of the expression: a missing
// policy (for example, an inherited grid-row number) is not an arbitrary value.
// Compare rich-text properties without the identity of their nested nodes.
static bool
search_property_equal (const athena::node::property& a,
                       const athena::node::property& b) {
  using namespace athena::node;
  if (a.data.index () != b.data.index ()) return false;
  if (const auto* rich= std::get_if<rich_text> (&a.data))
    return content_equal (rich->content,
      std::get<rich_text> (b.data).content);
  if (const auto* list= std::get_if<property::list> (&a.data)) {
    const auto& other= std::get<property::list> (b.data);
    if (list->size () != other.size ()) return false;
    for (std::size_t i=0; i<list->size (); ++i)
      if (!search_property_equal ((*list)[i], other[i])) return false;
    return true;
  }
  if (const auto* dict= std::get_if<property::dictionary> (&a.data)) {
    const auto& other= std::get<property::dictionary> (b.data);
    if (dict->size () != other.size ()) return false;
    auto j= other.begin ();
    for (auto i= dict->begin (); i != dict->end (); ++i, ++j)
      if (i->first != j->first ||
          !search_property_equal (i->second, j->second)) return false;
    return true;
  }
  return equal (a, b);
}

static bool
search_math_property (const std::string& key) {
  return key.compare (0, 5, "math:") == 0;
}

static bool
search_properties_match (const tree& source, const tree& query) {
  using namespace athena::node;
  const auto* s= get (source);
  const auto* q= get (query);
  static const property::dictionary empty;
  const auto& actual= s ? s->properties : empty;
  const auto& required= q ? q->properties : empty;
  for (const auto& [name, value]: required) {
    auto it= actual.find (name);
    if (it == actual.end () || !search_property_equal (it->second, value))
      return false;
  }
  // Unlike unrelated presentation properties, all native mathematical
  // policies must agree in both directions. An omitted row override means
  // 'inherit', not 'any row policy'.
  for (const auto& [name, value]: actual)
    if (search_math_property (name) && !required.count (name)) return false;
  return true;
}

static bool
search_native_math_node (tree t) {
  if (is_atomic (t)) return false;
  switch (L(t)) {
  case DELIMITED: case BIG_OPERATOR: case MATH_MIDDLE:
  case MATH_SCRIPTS: case MATH_ACCENT: case MATH_ANNOTATION:
  case MATH_LONG_ARROW: case MATH_GRID: case MATH_BLOCK:
  case MATH_VARIANT: case MATH_SYMBOL:
    return true;
  default: return false;
  }
}

void
tree_search_request::merge (range_set& sel, range_set ssel) {
  // range_set alternates begin/end paths. Limits count whole matches, not
  // individual path endpoints, across all descendant searches and merges.
  for (int i=0; i+1<N(ssel); i+=2) {
    if (N(sel) / 2 >= search_max_hits) break;
    if (N(sel) == 0 || path_less_eq (sel[N(sel)-1], ssel[i]))
      sel << ssel[i] << ssel[i+1];
  }
}

cursor_navigation
tree_search_request::navigation (path p) const {
  if (preparation)
    return cursor_navigation ([this] (path source) -> navigation_context {
      return {(*preparation) (source), contracts ().access};
    }, p, contracts ().input_only);
  return cursor_navigation (contracts ());
}

path
tree_search_request::source_start (tree t, path p) const {
  return is_atomic (t) ? start (t) : navigation (p).start (t);
}

path
tree_search_request::source_end (tree t, path p) const {
  return is_atomic (t) ? end (t) : navigation (p).end (t);
}

bool
tree_search_request::is_accessible_for_search (tree t, int i, path p) {
  if (is_func (t, RAW_DATA) || is_func (t, NAMED_SYMBOL)) return false;
  // A native mathematical descriptor is part of the node's representation,
  // not an expression child. Source access mode exposes physical tree slots
  // for editing/debugging, but must not turn sizing policies, variant kind or
  // delimiter endpoints into free-text search results. Structural math queries
  // still compare these descriptors in match()/select_direct().
  if (athena::math_v3::hidden_search_descriptor_slot (t, i)) return false;
  return is_func (t, HIDDEN) || navigation (p).contracts ().accessible (t, i);
}

/******************************************************************************
* Matching complex patterns inside strings
******************************************************************************/

bool
tree_search_request::match_atomic (athena::text::literal_search& source, tree what,
              int pos, int i, int& start, int& end) {
  if (i == 0) start= pos;
  if (i >= N(what)) {
    end= pos;
    if (initial_match_flag) return true;
    return pos == source.size ();
  }
  if (is_atomic (what[i])) {
    // An attributed atom cannot be represented by a substring of a different
    // atom; it needs an actual node on which to check its properties.
    if (const auto* meta= athena::node::get (what[i]))
      if (!meta->properties.empty ()) return false;
    auto hit= source.at (search_bytes (what[i]->label), pos);
    if (hit &&
        match_atomic (source, what, hit->end, i+1, start, end))
      return true;
    if (i == 0 && partial_match_flag)
      while (pos < source.size ()) {
        pos= source.next (pos);
        hit= what[i]->label == "" ? source.at ("", pos) :
          source.find (search_bytes (what[i]->label), pos);
        if (!hit) return false;
        pos= start= hit->begin;
        if (match_atomic (source, what, hit->end, i+1, start, end)) return true;
      }
    return false;
  }
  else if (is_func (what[i], WILDCARD, 1)) {
    if (i+1 >= N(what)) {
      end= source.size ();
      return true;
    }
    if (is_func (what[i+1], WILDCARD, 1))
      return match_atomic (source, what, pos, i+1, start, end);
    if (!is_atomic (what[i+1])) return false;
    while (pos < source.size ()) {
      auto hit= source.find (search_bytes (what[i+1]->label), pos);
      if (!hit) return false;
      pos= hit->begin;
      if (match_atomic (source, what, pos, i+1, start, end)) return true;
      if (pos < source.size ()) pos= source.next (pos);
    }
    return false;
  }
  else return false;
}

/******************************************************************************
* Matching
******************************************************************************/

bool
tree_search_request::match_cascaded (tree t, tree what, path p) {
  if (match (t, what, p)) return true;
  if (cascaded_match_flag && is_compound (t))
    for (int i=0; i<N(t); i++)
      if (is_accessible_for_search (t, i, p))
        if (match_cascaded (t[i], what, p * i))
          return true;
  return false;
}

// MathGrid rows and cells are positional storage, not a subsequence to match
// under the user's injective-search preference. Keep ordinary table search
// unchanged: ROW/CELL only acquire this constraint inside MATH_GRID.
bool
tree_search_request::match_math_grid_row (tree source, tree query, path p) {
  if (!is_func (source, ROW) || !is_func (query, ROW) ||
      N(source) != N(query) || !search_properties_match (source, query))
    return false;
  for (int i=0; i<N(query); ++i) {
    if (!is_func (source[i], CELL, 1) || !is_func (query[i], CELL, 1) ||
        !search_properties_match (source[i], query[i])) return false;
    if (is_atomic (query[i][0]) && query[i][0]->label == "") {
      if (!athena::node::content_equal (source[i][0], query[i][0]))
        return false;
    }
    else if (!match_cascaded (source[i][0], query[i][0], p * i * 0)) return false;
  }
  return true;
}

bool
tree_search_request::match (tree t, tree what, path p) {
  // A query with typed properties is a constraint on a real source node, not
  // merely on its flattened text. Text-vs-CONCAT matching is valid for a plain
  // pattern, but it cannot satisfy properties attached to the CONCAT wrapper.
  // Check this before the legacy blank/wildcard shortcuts as well.
  if (const auto* meta= athena::node::get (what))
    if (!meta->properties.empty () && L(t) != L(what)) return false;
  if (L(t) == L(what) && !search_properties_match (t, what)) return false;
  if (blank_match_flag && what == "") return true;
  if (is_func (what, WILDCARD, 1)) return true;
  if (is_func (t, RAW_DATA) || is_func (t, NAMED_SYMBOL))
    return athena::node::content_equal (t, what);
  if (is_atomic (t)) {
    athena::text::literal_search source (search_bytes (t->label), case_insensitive_match_flag);
    if (is_concat (what)) {
      int start, end;
      return match_atomic (source, what, 0, 0, start, end);
    }
    if (!is_atomic (what)) return false;
    if (partial_match_flag) return source.find (search_bytes (what->label)).has_value ();
    auto hit= source.at (search_bytes (what->label), 0);
    return hit && (initial_match_flag || hit->end == source.size ());
  }
  else if (injective_match_flag && !search_native_math_node (what)) {
    if (L(t) != L(what)) return false;
    int cur=0;
    for (int i=0; i<N(t); i++) {
      if (cur >= N(what)) return true;
      if (match_cascaded (t[i], what[cur], p * i)) cur++;
    }
    return cur >= N(what);
  }
  else {
    if (L(t) != L(what) || N(t) != N(what)) return false;
    if (L(what) == MATH_GRID) {
      for (int i=0; i<N(what); ++i)
        if (!match_math_grid_row (t[i], what[i], p * i)) return false;
      return true;
    }
    for (int i=0; i<N(t); i++)
      if (athena::math_v3::descriptor_slot (what, i)) {
        if (!athena::node::content_equal (t[i], what[i])) return false;
      }
      else if (search_native_math_node (what) && is_atomic (what[i]) &&
               what[i]->label == "") {
        // An empty script/annotation/content slot is structural data, not
        // the global blank-match wildcard for free-text search.
        if (!athena::node::content_equal (t[i], what[i])) return false;
      }
      else if (!match_cascaded (t[i], what[i], p * i)) return false;
    return true;
  }
}

/******************************************************************************
* Matching complex patterns inside concat tags
******************************************************************************/

bool
tree_search_request::search_concat (tree t, tree what, int pos, int i,
               path p, path cur, path& p1, path& p2) {
  //cout << "Search " << what << ", " << i
  //     << " in " << t << ", " << pos << "\n";
  if (pos >= N(t)) return false;
  if (is_atomic (t[pos])) {
    int j, k= i;
    while (k<N(what) &&
           (is_atomic (what[k]) || is_func (what[k], WILDCARD, 1))) k++;
    for (j=k; j>i; j--) {
      if (is_func (what[j-1], WILDCARD, 1)) continue;
      tree swhat= what (i, j);
      if (j == i+1) swhat= swhat[0];
      range_set sel;
      search (sel, t[pos], swhat, p * pos);
      if (N(sel) != 0) {
        bool c1= (i == 0 || sel[0] == (p * pos) * source_start (t[pos], p * pos));
        bool c2= (j == N(what) || sel[N(sel)-1] == (p * pos) * source_end (t[pos], p * pos));
        if (j<N(what) && is_func (what[j], WILDCARD, 1)) c2= true;
        if (i == 0) p1= sel[N(sel)-2];
        if (j == N(what)) p2= sel[1];
        if (i == 0 && is_func (what[0], WILDCARD, 1))
          p1= (p * 0) * source_start (t[0], p * 0);
        if (c1 && c2 && (i > 0 || path_less_eq (cur, p1))) {
          if (j >= N(what)) return true;
          if (search_concat (t, what, pos+1, j, p, cur, p1, p2)) return true;
        }
      }
    }
    if (i == 0 || is_func (what[i], WILDCARD, 1))
      return search_concat (t, what, pos+1, i, p, cur, p1, p2);
    return false;
  }
  else if (is_func (what[i], WILDCARD, 1)) {
    if (i == 0) {
      p1= (p * 0) * source_start (t[0], p * 0);
      if (!path_less_eq (cur, p1)) return false;
    }
    if (i+1 < N(what) && is_func (what[i+1], WILDCARD, 1))
      return search_concat (t, what, pos, i+1, p, cur, p1, p2);
    if (i+1 >= N(what)) {
      p2= (p * (N(t)-1)) * source_end (t[N(t)-1], p * (N(t)-1));
      return true;
    }
    if (search_concat (t, what, pos, i+1, p, cur, p1, p2)) return true;
    path dummy;
    return search_concat (t, what, pos+1, i, p, cur, dummy, p2);
  }
  else {
    range_set sel;
    search (sel, t[pos], what[i], p * pos);
    if (N(sel) != 0) {
      bool c1= (i == 0 || sel[0] == (p * pos) * source_start (t[pos], p * pos));
      bool c2= (i == N(what)-1 || sel[N(sel)-1] == (p * pos) * source_end (t[pos], p * pos));
      if (i == 0) p1= sel[0];
      if (i == N(what)-1) p2= sel[1];
      if (c1 && c2 && (i > 0 || path_less_eq (cur, p1))) {
        if (i+1 >= N(what)) return true;
        if (search_concat (t, what, pos+1, i+1, p, cur, p1, p2)) return true;
      }
    }
    if (i == 0) {
      range_set test;
      search (test, t[pos], what, p * pos);
      if (N(test) != 0) return false;
      return search_concat (t, what, pos+1, i, p, cur, p1, p2);
    }
    return false;
  }
}

/******************************************************************************
* Searching
******************************************************************************/

void
tree_search_request::search_string (range_set& sel, string s, tree what, path p,
                                   const std::function<bool()>& admit) {
  athena::text::literal_search source (search_bytes (s), case_insensitive_match_flag);

  if (is_atomic (what)) {
    int pos= 0;
    while (pos < N(s) && N(sel) / 2 < search_max_hits) {
      auto hit= source.find (search_bytes (what->label), pos);
      if (!hit) break;
      if (pos == 0 && admit && !admit ()) return;
      merge (sel, simple_range (p * int (hit->begin), p * int (hit->end)));
      // The empty text atom is a valid source/query value in XML v3. A
      // zero-length hit must still advance to the next grapheme.
      pos= hit->end > pos ? int (hit->end) : int (source.next (pos));
    }
  }
  else if (is_concat (what) && N(what) != 0) {
    for (int pos=0; pos<N(s) && N(sel) / 2 < search_max_hits; ) {
      int start, end;
      if (match_atomic (source, what, pos, 0, start, end)) {
        merge (sel, simple_range (p * start, p * end));
        pos= end > pos ? end : source.next (pos);
      }
      else break;
    }
  }
}

// A literal can only match an atom. Defer occurrence-specific macro
// contracts until a descendant actually matches; reuse them across siblings.
void
tree_search_request::search_literal (range_set& sel, tree t, tree what, path p,
                                     const std::function<bool()>& admit) {
  if (is_atomic (t)) {
    if (search_properties_match (t, what))
      search_string (sel, t->label, what, p, admit);
    return;
  }
  if (is_func (t, RAW_DATA) || is_func (t, NAMED_SYMBOL)) return;
  const bool fixed= contracts ().access == athena::contracts::access_policy::source ||
    athena::contracts::native_fields (L(t));
  std::optional<cursor_navigation> scope;
  std::optional<bool> admitted;
  for (int i=0; i<N(t) && N(sel)/2 < search_max_hits; ++i) {
    if (athena::math_v3::hidden_search_descriptor_slot (t, i)) continue;
    if (fixed && !is_func (t, HIDDEN) && !contracts ().accessible (t, i)) continue;
    search_literal (sel, t[i], what, p * i, [&] {
      if (!admitted) admitted= admit ();
      if (!*admitted || fixed || is_func (t, HIDDEN)) return *admitted;
      if (!scope) scope.emplace (navigation (p));
      return scope->contracts ().accessible (t, i);
    });
    if (admitted && !*admitted) break;
  }
}

void
tree_search_request::search_compound (range_set& sel, tree t, tree what, path p) {
  if (match (t, what, p)) {
    merge (sel, simple_range (p * source_start (t, p), p * source_end (t, p)));
    return;
  }
  for (int i=0; i<N(t); i++)
    if (is_accessible_for_search (t, i, p))
      search (sel, t[i], what, p * i);
}

void
tree_search_request::search_concat (range_set& sel, tree t, tree what, path p) {
  if (N(what) == 0) return;
  for (int pos=0; pos<N(t); ) {
    range_set ssel;
    search (ssel, t[pos], what, p * pos);
    if (N(ssel) != 0) {
      if (is_func (what[0], WILDCARD, 1))
        for (int i=0; i+1<N(ssel); i++)
          ssel[i]= (p * 0) * source_start (t[0], p * 0);
      if (is_func (what[N(what)-1], WILDCARD, 1))
        for (int i=0; i+1<N(ssel); i++)
          ssel[i+1]= (p * (N(t)-1)) * source_end (t[N(t)-1], p * (N(t)-1));
      merge (sel, ssel);
      pos++;
      continue;
    }
    path p1, p2, cur= (p * 0) * source_start (t[0], p * 0);
    if (N(sel) != 0) cur= sel[N(sel)-1];
    if (search_concat (t, what, pos, 0, p, cur, p1, p2)) {
      merge (sel, simple_range (p1, p2));
      int next= (p2 / p)->item;
      pos= max (pos+1, next);
    }
    else pos++;
  }
}

void
tree_search_request::search_document (range_set& sel, tree t, tree what, path p) {
  if (N(what) == 0) return;
  if (N(what) == 1) {
    // There is no next query paragraph: the multi-paragraph matcher starts
    // at child 1 and would otherwise index past the single query child.
    // Retain the usual search ranges within each individual source paragraph.
    for (int i=0; i<N(t); ++i)
      search (sel, t[i], what[0], p * i);
    return;
  }
  for (int i=0; i<N(t); i++) {
    bool found= false;
    range_set fsel;
    search (fsel, t[i], what[0], p * i);
    if (N(fsel) != 0 && fsel[N(fsel)-1] == (p * i) * source_end (t[i], p * i))
      if (N(sel) == 0 || path_less_eq (sel[N(sel)-1], fsel[N(fsel)-2])) {
        int cur= 1;
        for (int j=i+1; j<N(t); j++) {
          if (cur == N(what) - 1) {
            range_set lsel;
            search (lsel, t[j], what[cur], p * j);
            if (N(lsel) != 0) {
              if (lsel[0] != (p * j) * source_start (t[j], p * j)) break;
              merge (sel, simple_range (fsel[N(fsel) - 2], lsel[1]));
              found= true;
              i= j-1;
            }
            break;
          }
          else {
            range_set msel;
            search (msel, t[j], what[cur], p * j);
            if (N(msel) == 0) break;
            if (msel[0] != (p * j) * source_start (t[j], p * j)) break;
            if (msel[N(msel)-1] != (p * j) * source_end (t[j], p * j)) break;
            cur++;
            if (cur >= N(what)) break;
          }
        }
      }
    if (!found) search (sel, t[i], what, p * i);
  }
}

void
tree_search_request::search (range_set& sel, tree t, tree what, path p) {
  if (N(sel) / 2 >= search_max_hits) return;
  if (is_atomic (t)) {
    if (is_atomic (what) && !search_properties_match (t, what)) return;
    if (is_concat (what))
      if (const auto* meta= athena::node::get (what))
        if (!meta->properties.empty ()) return;
    search_string (sel, t->label, what, p);
  }
  else if (is_func (t, CONCAT) && is_func (what, CONCAT) &&
           search_properties_match (t, what))
    search_concat (sel, t, what, p);
  else if (is_func (t, DOCUMENT) && is_func (what, DOCUMENT) &&
           search_properties_match (t, what))
    search_document (sel, t, what, p);
  else
    search_compound (sel, t, what, p);
}

void
tree_search_request::search (range_set& sel, tree t, tree what, path p, path pos) {
  if (is_document (what) || is_atomic (t))
    search (sel, t, what, p);
  else if (is_concat (what) && is_concat (t))
    search (sel, t, what, p);
  else {
    if (is_nil (pos)) search (sel, t, what, p);
    else {
      int hits= 0;
      array<range_set> sub (N(t));
      if (pos->item >= 0 && pos->item < N(t))
        if (is_accessible_for_search (t, pos->item, p)) {
          search (sub[pos->item], t[pos->item], what, p * pos->item, pos->next);
          hits += N(sub[pos->item]);
        }
      for (int d=1; d<N(t); d++)
        for (int e=0; e<=1; e++) {
          if (hits / 2 >= search_max_hits) break;
          int i= (e==0? pos->item + d: pos->item - d);
          if (i >= 0 && i < N(t))
            if (is_accessible_for_search (t, i, p)) {
              search (sub[i], t[i], what, p * i);
              hits += N(sub[i]);
            }
        }
      for (int i=0; i<N(t); i++) sel << sub[i];
    }
  }
}

/******************************************************************************
* Selections inside specified contexts
******************************************************************************/

bool
tree_search_request::contains_select_region (tree t) {
  if (is_atomic (t)) return false;
  else if (is_func (t, SELECT_REGION, 1)) return true;
  else {
    for (int i=0; i<N(t); i++)
      if (contains_select_region (t[i]))
        return true;
    return false;
  }
}

// Within a native MathGrid, ROW/CELL are positional containers. Even when
// SELECT_REGION occurs in one cell, all other cells and row policies must
// match before a selection is published. Evaluate into a temporary range set:
// a later mismatch must not leave partial search hits behind.
bool
tree_search_request::select_math_grid (range_set& matched, tree source, tree query, path p) {
  if (N(source) != N(query)) return false;
  range_set pending;
  for (int row=0; row<N(query); ++row) {
    tree actual_row= source[row], pattern_row= query[row];
    if (!is_func (actual_row, ROW) || !is_func (pattern_row, ROW) ||
        N(actual_row) != N(pattern_row) ||
        !search_properties_match (actual_row, pattern_row)) return false;
    for (int column=0; column<N(pattern_row); ++column) {
      tree actual_cell= actual_row[column], pattern_cell= pattern_row[column];
      if (!is_func (actual_cell, CELL, 1) ||
          !is_func (pattern_cell, CELL, 1) ||
          !search_properties_match (actual_cell, pattern_cell)) return false;
      tree actual_body= actual_cell[0], pattern_body= pattern_cell[0];
      if (contains_select_region (pattern_body)) {
        range_set selected;
        select (selected, actual_body, pattern_body, p * row * column * 0);
        if (N(selected) == 0) return false;
        merge (pending, selected);
      }
      else if (is_atomic (pattern_body) && pattern_body->label == "") {
        if (!athena::node::content_equal (actual_body, pattern_body))
          return false;
      }
      else if (!match_cascaded (actual_body, pattern_body, p * row * column * 0)) return false;
    }
  }
  if (N(pending) == 0) return false;
  merge (matched, pending);
  return true;
}

void
tree_search_request::select_direct (range_set& sel, tree t, tree what, path p) {
  if (L(t) != L(what) || N(what) == 0 ||
      !search_properties_match (t, what)) return;
  if (search_native_math_node (what)) {
    if (N(t) != N(what)) return;
    if (L(what) == MATH_GRID) {
      select_math_grid (sel, t, what, p);
      return;
    }
    range_set pending;
    for (int i=0; i<N(what); ++i) {
      if (athena::math_v3::descriptor_slot (what, i)) {
        if (!athena::node::content_equal (t[i], what[i])) return;
      }
      else if (contains_select_region (what[i])) {
        range_set selected;
        select (selected, t[i], what[i], p * i);
        if (N(selected) == 0) return;
        merge (pending, selected);
      }
      else if (is_atomic (what[i]) && what[i]->label == "") {
        if (!athena::node::content_equal (t[i], what[i])) return;
      }
      else if (!match_cascaded (t[i], what[i], p * i)) return;
    }
    merge (sel, pending);
    return;
  }
  int cur=0;
  for (int i=0; i<N(t); i++)
    if (contains_select_region (what[cur])) {
      range_set ssel;
      select (ssel, t[i], what[cur], p * i);
      if (N(ssel) == 0) continue;
      int cur2= cur+1;
      for (int i2=i+1; i2<N(t); i2++)
        if (cur2 >= N(what)) break;
        else if (contains_select_region (what[cur2])) return;
        else if (match_cascaded (t[i2], what[cur2], p * i2)) cur2++;
      if (cur2 >= N(what)) merge (sel, ssel);
      continue;
    }
    else {
      if (match_cascaded (t[i], what[cur], p * i)) cur++;
      if (cur >= N(what)) return;
    }
}

void
tree_search_request::select_cascaded (range_set& sel, tree t, tree what, path p) {
  for (int i=0; i<N(t); i++)
    if (is_accessible_for_search (t, i, p))
      select (sel, t[i], what, p*i);  
}

void
tree_search_request::select (range_set& sel, tree t, tree what, path p) {
  if (is_func (what, SELECT_REGION, 1)) {
    // SELECT_REGION is a search instruction, not an XML v3 source node.
    // Compare the nested query against the source instead of treating the
    // instruction's absent properties as missing mathematical policies.
    if (is_empty (what[0]))
      merge (sel, simple_range (p * source_start (t, p), p * source_end (t, p)));
    else if (contains_select_region (what[0]))
      // A caller may already have chosen a subexpression inside a structured
      // query. Preserve that selection through an enclosing Vault math scope
      // instead of passing its instruction nodes to the ordinary matcher.
      select (sel, t, what[0], p);
    else
      search (sel, t, what[0], p);
  }
  else {
    range_set ssel;
    select_direct (ssel, t, what, p);
    if (N(ssel) > 0) merge (sel, ssel);
    else select_cascaded (sel, t, what, p);
  }
}

} // namespace

/******************************************************************************
* Front end
******************************************************************************/

range_set
search (const athena::contracts::source_contract_preparation& prepare,
        athena::contracts::access_policy access, tree t, tree what, path p,
        bool case_insensitive, int limit) {
  const bool literal= is_atomic (what) && what->label != "";
  const auto initial= literal ? nullptr : prepare (p);
  tree_search_request request ({
    literal ? athena::contracts::builtin_contracts () : *initial, access}, limit);
  request.preparation= &prepare;
  request.case_insensitive_match_flag= case_insensitive;
  range_set sel;
  if (literal) request.search_literal (sel, t, what, p, [] { return true; });
  else if (request.contains_select_region (what)) request.select (sel, t, what, p);
  else request.search (sel, t, what, p);
  return sel;
}

range_set
search_source (tree t, tree what, path p, int limit) {
  return search ({athena::contracts::builtin_contracts (),
                  athena::contracts::access_policy::source}, t, what, p, limit);
}

range_set
search (const athena::contracts::editing_query& context, tree t, tree what, path p, int limit) {
  tree_search_request request (context, limit);
  range_set sel;
  if (request.contains_select_region (what)) request.select (sel, t, what, p);
  else request.search (sel, t, what, p);
  return sel;
}

range_set
search (const athena::contracts::editing_query& context, tree t, tree what, path p,
        bool case_insensitive, int limit) {
  tree_search_request request (context, limit);
  request.case_insensitive_match_flag= case_insensitive;
  range_set sel;
  if (request.contains_select_region (what)) request.select (sel, t, what, p);
  else request.search (sel, t, what, p);
  return sel;
}

range_set
search (const athena::contracts::editing_query& context, tree t, tree what, path p, path pos, int limit) {
  tree_search_request request (context, limit);
  range_set sel;
  if (request.contains_select_region (what)) request.select (sel, t, what, p);
  else request.search (sel, t, what, p, pos);
  return sel;
}

range_set
search (const athena::contracts::editing_query& context, tree t, tree what, path p, path pos,
        bool case_insensitive, int limit) {
  tree_search_request request (context, limit);
  request.case_insensitive_match_flag= case_insensitive;
  range_set sel;
  if (request.contains_select_region (what)) request.select (sel, t, what, p);
  else request.search (sel, t, what, p, pos);
  return sel;
}


range_set
previous_search_hit (range_set sels, path cur, bool strict) {
  int i= (N(sels) >> 1) << 1;
  while (i >= 2 && !path_less_eq (sels[i-2], cur)) i -= 2;
  if (strict && i >= 2 && !path_less (sels[i-1], cur)) i -= 2;
  if (i >= 2) return range (sels, i-2, i);
  return range_set ();
}

range_set
next_search_hit (range_set sels, path cur, bool strict) {
  int i=0, n=N(sels);
  while (i+2 <= n && !path_less_eq (cur, sels[i+1])) i += 2;
  while (i+4 <= n && sels[i+1] == sels[i+2] && sels[i+1] == cur) i += 2;
  if (strict && i+2 <= n) i += 2;
  if (i+2 <= n) return range (sels, i, i+2);
  return range_set ();
}

range_set current_alt_selection (string name);

range_set
navigate_search_hit (path cur, bool forward, bool extreme, bool strict) {
  range_set sels= current_alt_selection ("alternate");
  if ((N(sels) & 1) == 1) sels= range (sels, 0, N(sels) - 1);
  if (N(sels) < 2) return range_set ();
  if (extreme && !forward) return range (sels, 0, 2);
  if (extreme && forward) return range (sels, N(sels)-2, N(sels));
  if (!forward) return previous_search_hit (sels, cur, strict);
  else return next_search_hit (sels, cur, strict);
}
