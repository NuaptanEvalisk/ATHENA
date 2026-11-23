// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once

#include <string>
#include <string_view>

namespace athena::text {

// Preserve UTF-8 code units at byte-oriented API boundaries, without locale conversion.
inline std::string utf8_bytes (std::u8string_view text) {
  return std::string (reinterpret_cast<const char*> (text.data ()), text.size ());
}

} // namespace athena::text
