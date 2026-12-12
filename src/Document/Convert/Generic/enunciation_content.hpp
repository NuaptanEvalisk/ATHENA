// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once
#include "Domains/Knowledge/enunciation_model.hpp"
#include "node_metadata.hpp"

namespace athena::document {
// Materialize rich fields for text-oriented readers without a typesetting environment.
inline tree enunciation_content (const tree& node) {
  const auto type= enunciation::standard_registry ().display_name (node);
  tree heading (CONCAT, string (type.c_str ()));
  for (const auto& key: {"name", "attribution"}) {
    bool first= true;
    for (const auto& field: enunciation::title_fields (node, key)) {
      heading << tree (first ? " " : ", ") << field;
      first= false;
    }
  }
  const auto& properties= athena::node::get (node)->properties;
  const auto year= properties.find ("year");
  if (year != properties.end ())
    if (const auto* value= std::get_if<std::string> (&year->second.data); value && !value->empty ())
      heading << tree (" (") << tree (string (value->c_str ())) << tree (")");
  return tree (DOCUMENT, tree (WITH, "font-series", "bold", heading), node[0]);
}
}
