/******************************************************************************
* MODULE     : interop_document.hpp
* DESCRIPTION: AUDM document source and native node resolution
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/
#pragma once
#include "../Engine/resolution.hpp"

namespace athena::interop {
std::shared_ptr<const resolver> document_resolver ();
binding buffer_document (std::uint64_t buffer_id);
binding read_only_slide (std::uint64_t buffer_id, const std::string& uuid);
}
