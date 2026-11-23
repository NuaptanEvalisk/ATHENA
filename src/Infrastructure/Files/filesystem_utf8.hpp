// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace athena::filesystem {

// A narrow path constructor uses the native encoding on Windows, not UTF-8.
inline std::filesystem::path from_utf8 (std::string_view text) {
  return std::filesystem::path (std::u8string (text.begin (), text.end ()));
}

} // namespace athena::filesystem
