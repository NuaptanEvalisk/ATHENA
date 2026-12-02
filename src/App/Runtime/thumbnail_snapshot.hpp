/******************************************************************************
* MODULE     : thumbnail_snapshot.hpp
* DESCRIPTION: POD page geometry published by an owning BufferActor
******************************************************************************/
#ifndef ATHENA_THUMBNAIL_SNAPSHOT_HPP
#define ATHENA_THUMBNAIL_SNAPSHOT_HPP

#include <cstdint>

struct thumbnail_page_bounds {
  std::int64_t x1= 0, y1= 0, x2= 0, y2= 0;
  // Row identity survives changes to its rendered content (e.g. outline pages).
  std::uint64_t source_key= 0;
  std::uint64_t content_signature= 0;
  std::int32_t slide= 0, division= 0;
};

struct thumbnail_manifest_header {
  std::uint64_t signature= 0;
  std::uint64_t style_signature= 0;
  std::uint64_t content_signature= 0;
  std::uint32_t count= 0;
  std::uint32_t active_page= 0;
  std::uint32_t flags= 0;
  std::uint32_t reserved= 0;
};

constexpr std::uint32_t THUMBNAIL_MANIFEST_SLIDES= 1U;

// Slide editing requests use the same owner-actor path for the toolbar,
// Insert menu, and Thumbnails context menu.
enum class slide_page_operation: std::uint64_t {
  // Page-indexed commands (playable slides only).
  duplicate, erase, copy, paste_before, paste_after,
  // Row-indexed commands (slides and section markers in document order).
  insert_before, insert_after, move_previous, move_next,
  division_before, division_after, retype_division, erase_division
};

#endif
