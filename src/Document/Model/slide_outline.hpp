// A division introduces the next physical slide without changing its folio.
#pragma once
#include "Document/Model/slide_page.hpp"
#include "Document/Model/heading_word_count.hpp"

namespace athena::slides {
inline int division_level (const tree& t) {
  if (!flag (t, "athena:slide-division")) return 0;
  if (is_compound (t, "section", 1)) return 1;
  if (is_compound (t, "subsection", 1)) return 2;
  if (is_compound (t, "subsubsection", 1)) return 3;
  return 0;
}
struct deck_row {
  tree source;
  path where;
  int slide, level;
};
struct deck_structure {
  std::vector<deck_row> rows;
  int count= 0;
  explicit deck_structure (const tree& root) { collect (root, path ()); }
  int row_at (path cursor) const {
    for (int i=0; i<int (rows.size ()); ++i)
      if (common (rows[i].where, cursor) == rows[i].where) return i;
    return 0;
  }
  void collect (const tree& t, path p) {
    if (is_document (t)) {
      for (int i=0; i<N(t); ++i) collect (t[i], p * i);
    }
    else if (int level= division_level (t)) rows.push_back ({t,p,count,level});
    else if (is_func (t, SLIDE_PAGE, 1)) rows.push_back ({t,p,count++,0});
  }
  // Each entry carries the label, depth, target slide and whether it is
  // optional (a content title rather than a section).
  int playback_count () const {
    int n= int (rows.size ());
    while (n && rows[n-1].slide == count) --n;
    return n;
  }
  tree outline (bool playback= false) const {
    tree entries (TUPLE);
    std::vector<string> targets;
    for (const auto& row: rows) if (!row.level)
      targets.push_back ("athena-slide-" * string (node::id (row.source).c_str ()));
    int depth= 0;
    for (int i=0, n=playback_count (); i<n; ++i) {
      const auto& row= rows[i];
      tree title= "";
      bool content= false;
      if (row.level) {
        depth= row.level;
        title= athena_heading_title (row.source);
      }
      else {
        const auto type= kind (row.source);
        if (type == "outline" || type == "title") continue;
        content= type != "section";
        if (!content) depth= 1;
        title= value (row.source, {"title", "", ""}, {});
        if (title == "") {
          if (content) continue;
          title= "Untitled section";
        }
        else title= athena_plain_text_projection (title);
      }
      entries << tree (TUPLE, title, as_string (content ? depth+1 : depth),
                       as_string (playback ? i : row.slide), content ? "true" : "false",
                       playback && row.level ? "athena-slide-division-" * as_string (i) : targets[row.slide]);
    }
    return entries;
  }
};
}
