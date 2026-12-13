/******************************************************************************
* MODULE     : interop_buffers.hpp
* DESCRIPTION: Vault-independent AUDM access to live document buffers
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/
#pragma once
#include "../Engine/resolution.hpp"

namespace athena::interop {
std::shared_ptr<const resolver> buffers_resolver ();
binding buffer_slideshow (std::uint64_t id);
binding buffer_rehearsal (std::uint64_t id);
std::shared_ptr<const resolver> rehearsal_resolver ();
}
