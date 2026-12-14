/******************************************************************************
* MODULE     : document_node_model.hpp
* DESCRIPTION: Explicit detached source identities and typed property schemas
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef ATHENA_DOCUMENT_NODE_MODEL_HPP
#define ATHENA_DOCUMENT_NODE_MODEL_HPP

#include "Core/Types/node_metadata.hpp"
#include "Document/NodeContracts/contract_scope.hpp"
#include "modification.hpp"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace athena::document_node {

using source_path= std::vector<int>;

enum class issue {
  invalid_body, invalid_id, duplicate_id, unsupported_ambiguous_role,
  invalid_role_declaration, allocation_failed, resource_limit,
  invalid_metadata, missing_property, unknown_property, wrong_property_type,
  invalid_property_value, unsafe_rich_text, invalid_path, protected_property,
  stale_properties
};

struct diagnostic {
  source_path where;
  // Nonempty for metadata, including nested dictionary/list/rich-text values.
  std::string property;
  issue code;
  std::string detail;
};

struct limits {
  std::size_t maximum_nodes= 1000000;
  std::size_t maximum_depth= 256;
};

enum class semantic_role { content, heading, enunciation, data };
enum class child_role { content, inline_content, body, data };

struct role_declaration {
  semantic_role role= semantic_role::content;
  std::string category;
  // Exactly one role per physical child, including non-content arguments.
  std::vector<child_role> children;
};

// The caller supplies already-known semantic contracts, not expanded/evaluated
// trees. For a registry legacy entry, return enunciation, registry.category(t),
// and [body] or [inline_content, body] according to its declared legacy layout.
// Standard headings/titles use athena_heading_level/athena_heading_title_tree;
// custom heading roles belong here. Footnotes/captions use these contracts or
// DRD child roles, not a separate exclusion list.
// Return nullopt for built-in handling or DRD; unknown/ambiguous roles are errors.
// The standard resolver consumes the shared registry, not a second kind list.
using role_resolver=
  std::function<std::optional<role_declaration> (const tree&)>;
// Source-entry contracts for custom macros. The provider owns preparation;
// identity planning does not evaluate the document or borrow the caret scope.
using source_contract_preparation=
  std::function<std::shared_ptr<const contracts::contract_scope> (const source_path&)>;
// Only the document loader may opt into preserving unresolved macros as
// opaque content. A missing preparation or an invalid contract is still fatal.
using missing_macro_policy= std::function<bool (const std::string&, const source_path&)>;
std::optional<role_declaration> standard_source_role (const tree&);

enum class identity_role { body, paragraph, heading, enunciation };

struct identity_request {
  source_path where;
  identity_role role;
  std::string category;
};

// Called only for missing IDs, once per candidate, in source preorder. A pure
// allocator keyed by document identity + request path gives reproducible IDs.
// Return a canonical UUID. No random default, repair, collision retry or clock.
using identity_allocator= std::function<std::string (const identity_request&)>;

struct assigned_identity {
  identity_request request;
  std::string id;
};

struct identity_result {
  // Engaged only on complete success; input is never mutated or normalized.
  std::optional<tree> body;
  std::vector<assigned_identity> assigned;
  // Verified metadata ownership, including IDs allocated in this operation.
  // Allows a fresh source index to adopt the completed baseline without
  // repeating the same document-wide audit and role planning.
  std::map<source_path, std::set<std::string>> owners;
  std::vector<diagnostic> diagnostics;
  bool ok () const { return body.has_value () && diagnostics.empty (); }
};

struct source_path_classification {
  bool content= false;
  std::vector<diagnostic> diagnostics;
  bool ok () const { return diagnostics.empty (); }
};

// Classify one BODY-relative path using the exact same source-role contracts as
// identity planning. `content=false` with no diagnostics means the path lies in
// derived/data structure and must not become a source identity authority.
source_path_classification classify_source_path (
  const tree& body, const source_path& where, const contracts::contract_scope& context,
  const role_resolver& roles, limits budget= {},
  const source_contract_preparation& contexts= {});

// Input is the extracted DOCUMENT body, NOT its file envelope or a BODY wrapper.
// Assign root/nested content DOCUMENTs, their paragraph children (atoms and
// CONCATs included), and semantic headings/enunciations even inside wrappers.
// Existing IDs everywhere, including excluded data and property rich text, are
// retained and reserved; duplicate source occurrences are rejected, not merged.
// Heuristic macro expansion, Scheme, editor state and source properties do not
// execute. The caller supplies an explicit read-only native contract scope.
// Ambiguity/duplicates fail before allocator calls. Allocator side effects cannot
// be rolled back if a later allocation fails; prefer a pure allocator.
identity_result assign_detached_source_ids (
  const tree& body, const contracts::contract_scope& context, const role_resolver& roles,
  const identity_allocator& allocate, limits budget= {},
  const source_contract_preparation& contexts= {}, const missing_macro_policy& recover= {});

struct identity_edit_plan {
  std::vector<modification> changes;
  std::vector<assigned_identity> assigned;
  std::vector<diagnostic> diagnostics;
  source_path scope;
  // When sibling edits merge at the root, unchanged earlier paragraphs keep
  // their source positions and UUID owners. Only the affected suffix is reset.
  std::optional<int> root_suffix_begin;
  std::uint64_t revision= 0;
  // Rich-property identities belong to their containing source node here;
  // they never pretend to occupy ordinary body child indices.
  std::map<source_path, std::set<std::string>> owners;
  bool ok () const { return diagnostics.empty (); }
};

// Actor-local index and transaction planner. Initialize once from authoritative
// source, observe BODY-relative edits, prepare, then apply before history
// confirmation. No tree is retained, cloned, or shared by this index.
// A common affected ancestor absorbs structural path shifts within a batch.
// Text edits inspect only that branch and its semantic ancestors. Structural
// edits may inspect their affected container, but never copy its content.
class source_identity_state {
  std::set<std::string> unresolved_macros;
  std::map<source_path, std::set<std::string>> owners;
  std::map<std::string, source_path> locations;
  std::optional<source_path> dirty;
  // Deep source snapshots make a root-level replacement's unchanged prefix
  // verifiable, even when the modification reports only the DOCUMENT root.
  // Unlike aliases to the editor tree, these cannot change in-place.
  std::vector<tree> committed_children;
  tree committed_header;
  std::uint64_t revision= 0;
  bool ready= false, applying= false;
public:
  std::vector<diagnostic> initialize (const tree&, limits budget= {});
  // Only use ownership returned by successful assign_detached_source_ids.
  // That operation has already audited every existing ID and planned every
  // required source role; its generated IDs have been checked for uniqueness.
  void adopt_complete_assignment (const tree& body,
    std::map<source_path, std::set<std::string>> validated_owners,
    std::set<std::string> unresolved= {});
  // Activation/load boundary for an already migrated source body. Validate
  // both uniqueness and complete role identities, without assigning IDs or
  // mutating source. Failure leaves this index unusable. This is not migration
  // or a vault-global uniqueness check.
  std::vector<diagnostic> initialize_complete (
    const tree&, const contracts::contract_scope&, const role_resolver&, limits budget= {},
    const source_contract_preparation& contexts= {});
  void observe (modification);
  bool pending () const { return !ready || dirty.has_value (); }
  std::uint64_t generation () const { return revision; }
  identity_edit_plan prepare (const tree&, const contracts::contract_scope&, const role_resolver&,
                              const identity_allocator&, limits budget= {},
                              const source_contract_preparation& contexts= {}) const;
  // Uses native observer-aware modifications, hence joins the caller's undo
  // transaction. The owner must cancel that transaction if applying throws.
  void apply (tree& body, const identity_edit_plan&);
  // After history rollback, rebuild from its actual result: the index may
  // already reflect an applied plan whose transaction was not confirmed.
  // Failure leaves the state pending and unusable, never silently current.
  // Undo/redo of confirmed edits must instead be observed normally.
  std::vector<diagnostic> cancelled (const tree&, limits budget= {});
};

bool is_namespaced_extension (const std::string& name);

// Read-only validation of this node's properties, not a migration. Canonical
// enunciation shape is validated, including unknown kinds, as is the canonical
// program shape/language property. Other node types may carry namespaced
// extensions only. Unknown unnamespaced keys are diagnosed,
// never removed. All eight metadata types are allowed in extension values.
// Rich text is stored source data: unknown tags need no DRD/renderer contract.
// Validate structure, UTF-8, references and budgets, rejecting opaque runtime
// objects, raw data, uninitialized trees and cycles, not unfamiliar markup.
// No renderer, role callback, expansion or evaluation is invoked. Validation
// grants no execution capability; consumers must enforce that boundary when
// presenting stored content, including trees with executable-looking tags.
std::vector<diagnostic> validate_node_properties (
  const tree& source, limits budget= {});

struct property_edit {
  node::property::dictionary set;
  std::vector<std::string> remove;
  bool ensure_id= false;
};

struct prepared_property_edit {
  // Empty on a successful no-op. Apply only on the owner, before another edit.
  std::optional<modification> change;
  std::string id;
  std::vector<diagnostic> diagnostics;
  bool ok () const { return diagnostics.empty (); }
};

// Preflight only; neither mutates source nor deep-copies its body. The scope
// must be the owning document for live edits, so rich-text IDs cannot collide
// with body IDs. Metadata is cloned, untouched children remain owner-local.
// UUIDs can only be assigned when absent. Reserved artifact bindings cannot be
// edited here. Apply the returned modification through the observer/history
// path, never node::set on a live source. This is not a cross-actor API.
prepared_property_edit prepare_property_edit (
  const tree& scope, const source_path& where, const property_edit& edit,
  limits budget= {});

// Detached, body-free draft for a property editor. The caller must separately
// retain an owner-checked node lease; a path or this header is not an identity.
tree property_header (const tree& source);
// Compare-and-edit against the captured header. Body edits are allowed, but
// changed properties/tag or a modified UUID reject the entire draft. Unknown
// unchanged extensions and reserved bindings are preserved without rewriting.
prepared_property_edit prepare_property_replacement (
  const tree& scope, const source_path& where, const tree& expected_header,
  const tree& desired_header, limits budget= {});

// Internal Artifact-producer boundary for the reserved role -> artifact UUID
// dictionary. Unlike ordinary property edits, this may write
// athena:artifact-bindings and may assign the source UUID when the extracted
// object does not already have one. The caller still applies the returned
// observer-aware modification on the owner/detached transaction it controls.
// An existing different binding is never overwritten: source metadata is the
// identity authority once present.
prepared_property_edit prepare_artifact_binding (
  const tree& scope, const source_path& where, const std::string& role,
  const std::string& artifact_uuid, const std::string& source_uuid= {},
  limits budget= {});

} // namespace athena::document_node

#endif // ATHENA_DOCUMENT_NODE_MODEL_HPP
