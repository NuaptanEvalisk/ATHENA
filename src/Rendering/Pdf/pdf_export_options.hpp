// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once
#include "Document/Convert/Generic/conversion_options.hpp"

namespace athena::pdf {
// Only the synchronous rendering phase borrows this actor's request. A
// transient DataArt buffer receives its own serialized copy via buffer_export.
inline thread_local const conversion_options* current_options= nullptr;
class export_scope {
  const conversion_options* previous= current_options;
public:
  explicit export_scope (const conversion_options& options) { current_options= &options; }
  export_scope (const export_scope&)= delete;
  ~export_scope () { current_options= previous; }
};

inline string option (const char* key, string fallback= "") {
  if (current_options) {
    auto it= current_options->find (key);
    if (it != current_options->end ())
      return string (it->second.data (), it->second.size ());
  }
  return fallback;
}
}
