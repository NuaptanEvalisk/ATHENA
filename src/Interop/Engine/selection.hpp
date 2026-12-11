/******************************************************************************
* MODULE     : selection.hpp
* DESCRIPTION: AUDM selector and predicate data model
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/
#pragma once

#include "Interop/Engine/value.hpp"
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace athena::interop {

struct predicate {
  enum class kind { constant, exists, comparison, conjunction, disjunction,
                    negation };
  kind type = kind::constant;
  bool constant = true;
  std::string property;
  std::string operation;
  value literal;
  std::vector<predicate> operands;

  bool matches (const value& properties) const;
  bool operator== (const predicate&) const = default;
};

struct traversal_limits {
  std::optional<std::uint64_t> max_depth;
  std::optional<std::uint64_t> max_matches;
  std::optional<std::uint64_t> max_duration_ms;
  bool operator== (const traversal_limits&) const = default;
};

struct selector {
  enum class kind { default_resource, name, local, scoped, recursive, index };
  kind type = kind::name;
  std::string name;
  predicate filter;
  traversal_limits limits;
  // Document-domain positions: child indices for [n], or matching-result
  // indices when appended to a selector. Never implicit numeric path names.
  std::vector<std::uint64_t> positions;
  bool operator== (const selector&) const = default;
};

using selection = std::vector<selector>;
// Throws std::invalid_argument; parsing does not consult any resource subsystem.
selection parse_selection (const std::string& source);

} // namespace athena::interop
