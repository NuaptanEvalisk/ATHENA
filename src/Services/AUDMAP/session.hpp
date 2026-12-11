/******************************************************************************
* MODULE     : session.hpp
* DESCRIPTION: Connection-owned AUDMAP session and trust policy interfaces
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/
#pragma once
#include "Services/AUDMAP/protocol.hpp"
#include "resolution.hpp"
#include <algorithm>
#include <map>
#include <set>

namespace athena::interop {
struct capability_mask {
  // The "*" entry is the fallback for resource types without an explicit entry.
  bool enforced = false;
  bool resolve = true;
  std::set<std::string> commands;
  bool confirmation_required = true;
};

struct entry_policy {
  enum class mode { unrestricted, allow, deny };
  mode policy = mode::unrestricted;
  std::vector<std::string> expressions;
  std::vector<selection> prefixes;
  void add (std::string expression) {
    if (!expression.empty () && expression.back () == '/') expression.pop_back ();
    prefixes.push_back (parse_selection (expression));
    expressions.push_back (std::move (expression));
  }
  bool permits (const selection& s) const {
    if (policy == mode::unrestricted) return true;
    for (const auto& p: prefixes)
      if (p.size () <= s.size () && std::equal (p.begin (), p.end (), s.begin ()))
        return policy == mode::allow;
    return policy == mode::deny;
  }
};

// Called with a frozen semantic request; completion may run on the GUI thread.
// Neither the request nor callback gives the GUI access to ticket-owned state.
using authorization = std::function<void (value, std::function<void (bool)>)>;

class protocol_session {
  struct impl;
  std::shared_ptr<impl> implementation;
public:
  protocol_session (resolution_workers& resolutions, resolution_workers& operations,
    std::shared_ptr<const resolver_registry> registry, trust_mode trust,
    authorization authorize, std::function<void (value)> send,
    std::map<std::string, capability_mask> capabilities = {}, entry_policy entries = {});
  ~protocol_session ();
  protocol_session (const protocol_session&) = delete;
  protocol_session& operator= (const protocol_session&) = delete;
  // All three methods run on the connection owner's thread, not worker threads.
  void receive (const value& message);
  void poll ();
  void disconnect ();
};
} // namespace athena::interop
