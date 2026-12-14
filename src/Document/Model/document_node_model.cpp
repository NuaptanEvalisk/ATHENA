/******************************************************************************
* MODULE     : document_node_model.cpp
* DESCRIPTION: Explicit detached source identities and typed property schemas
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Document/Model/document_node_model.hpp"
#include "Document/NodeContracts/native_fields.hpp"
#include "Document/NodeContracts/builtin_contracts.hpp"
#include "Document/NodeContracts/editing_query.hpp"
#include "Document/Model/heading_word_count.hpp"
#include "Document/Model/document_node_copy.hpp"
#include "Domains/Knowledge/enunciation_model.hpp"
#include "Document/Model/program_model.hpp"
#include "Document/Model/slide_motion.hpp"
#include "unicode_text.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace athena::document_node {
namespace {

std::string bytes (const string& value) {
  return std::string (value.data (), N(value));
}

bool tagged (const tree& source, const char* tag) {
  return is_compound (source) && as_string (L(source)) == tag;
}

bool canonical_enunciation (const tree& source) {
  return tagged (source, "enunciation");
}

// These are source-language boundaries, not semantic enunciation categories.
bool excluded (const tree& source) {
  if (!is_compound (source)) return false;
  switch (L(source)) {
  case ASSIGN: case PROVIDE: case MACRO: case XMACRO: case DRD_PROPS:
  case QUOTE: case QUASI: case QUASIQUOTE: case UNQUOTE: case VAR_UNQUOTE:
  case EVAL: case EVAL_ARGS: case EXTERN: case COMPOUND: case MAP_ARGS:
  case IF: case VAR_IF: case CASE: case WHILE: case FOR_EACH:
  case USE_PACKAGE: case USE_MODULE:
  case SCRIPT: case ACTION: case WRITE: case GET_ATTACHMENT:
  case INACTIVE: case VAR_INACTIVE: case REWRITE_INACTIVE:
  case INLINE_TAG: case OPEN_TAG: case MIDDLE_TAG: case CLOSE_TAG:
  case RAW_DATA: case COLLECTION: case ASSOCIATE: case TUPLE:
    return true;
  default: break;
  }
  const auto tag= bytes (as_string (L(source)));
  static const std::set<std::string> tags {
    "style", "initial", "references", "auxiliary", "hide-preamble",
    "show-preamble", "preamble", "verbatim", "code", "code*", "code-block",
    "session", "input", "output", "script-input", "script-output"
  };
  return tags.count (tag) != 0;
}

struct failure {
  diagnostic value;
};

[[noreturn]] void fail (const source_path& where, issue code,
                       const std::string& detail, const std::string& property= "") {
  throw failure {{where, property, code, detail}};
}

struct traversal_budget {
  limits limit;
  std::size_t nodes= 0;
  void enter (std::size_t depth, const source_path& where,
              const std::string& property= "") {
    if (depth > limit.maximum_depth || ++nodes > limit.maximum_nodes)
      fail (where, issue::resource_limit, "Source traversal budget exceeded", property);
  }
};

// Audit every identity without interpreting data as document content. Shared
// source occurrences count separately, even if they share a tree_rep pointer.
class identity_audit {
  traversal_budget budget;
  std::set<const tree_rep*> active;
  std::set<std::string> identities;
  std::map<source_path, std::set<std::string>> owners;
  source_path property_owner;

  void value (const node::property& property, source_path& where,
              const std::string& key, std::size_t depth) {
    budget.enter (depth, where, key);
    if (const auto* list= std::get_if<node::property::list> (&property.data)) {
      for (std::size_t i= 0; i < list->size (); ++i)
        value ((*list)[i], where, key + "[" + std::to_string (i) + "]", depth + 1);
    }
    else if (const auto* dict= std::get_if<node::property::dictionary> (&property.data)) {
      for (const auto& entry: *dict)
        value (entry.second, where, key + "/" + entry.first, depth + 1);
    }
    else if (const auto* text= std::get_if<node::rich_text> (&property.data))
      visit (text->content, where, key + "/rich-text", depth + 1);
  }

  void visit (const tree& source, source_path& where, const std::string& key,
              std::size_t depth) {
    budget.enter (depth, where, key);
    if (is_generic (source))
      fail (where, issue::invalid_metadata, "Opaque trees are not detached source", key);
    if (!active.insert (inside (source)).second)
      fail (where, issue::invalid_metadata, "Cyclic source tree", key);
    if (const auto* metadata= node::get (source)) {
      if (!metadata->id.empty ()) {
        if (!node::valid_id (metadata->id))
          fail (where, issue::invalid_id, metadata->id, key);
        if (!identities.insert (metadata->id).second)
          fail (where, issue::duplicate_id, metadata->id, key);
        owners[key.empty () ? where : property_owner].insert (metadata->id);
      }
      const auto saved_owner= property_owner;
      if (key.empty ()) property_owner= where;
      for (const auto& entry: metadata->properties)
        value (entry.second, where, key + "/" + entry.first, depth + 1);
      property_owner= saved_owner;
    }
    if (is_compound (source)) {
      for (int i= 0; i < N(source); ++i) {
        where.push_back (i);
        visit (source[i], where, key, depth + 1);
        where.pop_back ();
      }
    }
    active.erase (inside (source));
  }

public:
  explicit identity_audit (limits limit): budget {limit} {}
  std::set<std::string> inspect (const tree& source,
      std::map<source_path, std::set<std::string>>* collected= nullptr) {
    source_path where;
    visit (source, where, "", 0);
    if (collected) *collected= std::move (owners);
    return std::move (identities);
  }
};

role_declaration native_roles (const tree& source,
                              const contracts::native_node_fields& fields) {
  role_declaration result;
  for (int i=0; i<N(source); ++i) {
    switch (fields.child (i, N(source))->role) {
    case contracts::field_role::data:
      result.children.push_back (child_role::data); break;
    case contracts::field_role::content:
      result.children.push_back (child_role::content); break;
    case contracts::field_role::inline_content:
      result.children.push_back (child_role::inline_content); break;
    case contracts::field_role::body:
      result.children.push_back (child_role::body); break;
    }
  }
  return result;
}

role_declaration roles_for (const tree& source, const contracts::contract_scope& descriptors,
                            const role_resolver& resolve, const source_path& where,
                            const source_contract_preparation& contexts= {},
                            const missing_macro_policy& recover= {}) {
  if (excluded (source)) return {semantic_role::data, "", {}};
  if (is_func (source, WITH) || is_func (source, STYLE_WITH) ||
      is_func (source, VAR_STYLE_WITH)) {
    if (N(source) < 1 || (N(source) & 1) == 0)
      fail (where, issue::unsupported_ambiguous_role, "Malformed source bindings");
    const tree* mode= nullptr;
    for (int i= 0; i + 1 < N(source); i+= 2) {
      if (!is_atomic (source[i]))
        fail (where, issue::unsupported_ambiguous_role, "Computed binding name cannot be classified without evaluation");
      if (source[i] == "mode") mode= &source[i + 1];
    }
    if (mode) {
      if (!is_atomic (*mode))
        fail (where, issue::unsupported_ambiguous_role, "Computed mode cannot be classified without evaluation");
      if (*mode == "prog" || *mode == "src")
        return {semantic_role::data, "", {}};
      if (*mode != "text" && *mode != "math")
        fail (where, issue::unsupported_ambiguous_role, "Unknown source mode");
    }
  }
  std::optional<role_declaration> supplied;
  if (resolve) supplied= resolve (source);
  if (supplied && supplied->role != semantic_role::data &&
      supplied->children.size () != static_cast<std::size_t> (N(source)))
    fail (where, issue::invalid_role_declaration, "Expected one role per physical child");

  if (canonical_enunciation (source)) {
    if (N(source) != 1 || !is_func (source[0], DOCUMENT))
      fail (where, issue::invalid_role_declaration, "Canonical enunciation requires one DOCUMENT body");
    if (supplied && (supplied->role != semantic_role::enunciation ||
                     supplied->children != std::vector<child_role> {child_role::body}))
      fail (where, issue::invalid_role_declaration, "Conflicting canonical enunciation roles");
    return {semantic_role::enunciation, supplied ? supplied->category : "",
            {child_role::body}};
  }
  if (const auto* fields= contracts::native_fields (L(source))) {
    if (!contracts::native_field_shape (source))
      fail (where, issue::invalid_role_declaration,
            "Source does not match native fields of " + fields->name);
    role_declaration result= native_roles (source, *fields);
    if (supplied) {
      if (supplied->children != result.children)
        fail (where, issue::invalid_role_declaration,
              "Conflicting native field roles for " + fields->name);
      return *supplied;
    }
    return result;
  }
  if (supplied) return *supplied;
  if (athena_heading_level (source) > 0 || athena_heading_title_tree (source)) {
    if (N(source) > 1)
      fail (where, issue::unsupported_ambiguous_role, "Heading arity needs an explicit role contract");
    return {semantic_role::heading, "heading",
            std::vector<child_role> (N(source), child_role::inline_content)};
  }

  // An unknown nullary source macro has no payload whose semantic role could
  // be misclassified.  Treat the persisted wrapper as content while retaining
  // the conservative rejection below for every unknown macro with children.
  if (N(source) == 0)
    return {semantic_role::content, "", {}};

  // Style editing declarations cannot change persisted primitive structure.
  // Primitives not yet described by named native fields still take their
  // physical roles from the immutable native baseline, never a cursor scope.
  const bool builtin= contracts::builtin_label (as_string (L(source)));
  const auto prepared= !builtin && contexts ? contexts (where) : nullptr;
  if (!builtin && contexts && !prepared)
    fail (where, issue::unsupported_ambiguous_role,
          "Source-entry contract is not prepared for " + bytes (as_string (L(source))));
  const auto& source_contracts= builtin ? contracts::builtin_contracts () :
    prepared ? *prepared : descriptors;
  if (!athena::contracts::editing_query {source_contracts}.contains (as_string (L(source)))) {
    const auto name= bytes (as_string (L(source)));
    // Reserve existing IDs throughout the subtree via identity_audit, but
    // do not invent semantic roles for arguments of an undefined macro.
    if (prepared && recover && recover (name, where))
      return {semantic_role::content, "", std::vector<child_role> (N(source), child_role::data)};
    fail (where, issue::unsupported_ambiguous_role, "No native or explicit body-role contract for " + name);
  }
  const auto& info= source_contracts.resolve (L(source));
  if (!info.layout.accepts (N(source)))
    fail (where, issue::unsupported_ambiguous_role, "Arity does not match node contract");

  // Source identity roles consume one resolved contract, not view-dependent
  // accessibility getters or separate positional descriptor lookups.
  if (info.type == TYPE_CODE || info.type == TYPE_RAW)
    return {semantic_role::data, "", {}};
  role_declaration result;
  for (int i= 0; i < N(source); ++i) {
    const int index= info.layout.index (i, N(source));
    if (index < 0 || index >= int(info.fields.size ()))
      fail (where, issue::unsupported_ambiguous_role, "Node contract has no physical child role");
    const auto& child= info.fields[index];
    // A transparent WITH-like macro returns its final argument through only
    // WITH-like wrappers. Parameter analysis finds that argument without an
    // enclosing typed expression and leaves TYPE_UNKNOWN. The descriptor's
    // with_like contract, unlike accessibility alone, proves it is content.
    // Other unknown arguments remain errors; no tag-name guesses are involved.
    const bool transparent_body= child.type == TYPE_UNKNOWN &&
      i+1 == N(source) && info.with_like;
    if (child.type == TYPE_ADHOC || child.type == TYPE_ERROR ||
        (child.type == TYPE_UNKNOWN && !transparent_body))
      fail (where, issue::unsupported_ambiguous_role,
            "Node contract child role is ambiguous for " + bytes (as_string (L(source))) +
            "[" + std::to_string (i) + "]");
    if ((!transparent_body && child.type != TYPE_REGULAR) ||
        child.accessible == ACCESSIBLE_NEVER) {
      result.children.push_back (child_role::data);
      continue;
    }
    const tree mode= contracts::field_environment_read (tree (child.environment), "mode", "");
    if (mode == "prog" || mode == "src") {
      result.children.push_back (child_role::data);
      continue;
    }
    if (child.block == BLOCK_REQUIRE_INLINE)
      result.children.push_back (child_role::inline_content);
    else if (transparent_body)
      // Transparent formatting does not introduce a paragraph just because
      // its formal parameter is called "body". A nested DOCUMENT still
      // introduces its own structural body boundary in identity_planner.
      result.children.push_back (child_role::content);
    // A bootstrap field's default block policy alone is not evidence of a
    // declared paragraph/body boundary.
    // Nested DOCUMENTs are recognized structurally; other body slots need a
    // named native contract or the caller's explicit role declaration.
    else if (info.attribute ("name-" + std::to_string (index)) == "body")
      result.children.push_back (child_role::body);
    else result.children.push_back (child_role::content);
  }
  return result;
}

class identity_planner {
  const contracts::contract_scope& descriptors;
  const role_resolver& resolve;
  source_contract_preparation contexts;
  missing_macro_policy recover;
  traversal_budget budget;
  source_path where;
  source_path scope;
  int root_begin= 0;
  std::vector<identity_request> candidates;

  void visit (const tree& source, child_role context, bool paragraph,
              std::size_t depth) {
    budget.enter (depth, where);
    if (context == child_role::data || excluded (source)) return;
    if (is_atomic (source)) {
      if (paragraph || context == child_role::body)
        candidates.push_back ({where, identity_role::paragraph, ""});
      return;
    }
    if (is_func (source, DOCUMENT)) {
      if (context == child_role::inline_content) {
        // Rich inline arguments (for example a heading title containing MARKED)
        // may be serialized as a one-item DOCUMENT wrapper.  Treat that wrapper
        // as transparent inline structure rather than inventing a nested body
        // identity.  A genuinely multi-paragraph DOCUMENT remains invalid in an
        // inline-only slot.
        if (N(source) != 1)
          fail (where, issue::unsupported_ambiguous_role,
                "Multi-paragraph DOCUMENT in an inline-only slot");
        where.push_back (0);
        visit (source[0], child_role::inline_content, false, depth + 1);
        where.pop_back ();
        return;
      }
      candidates.push_back ({where, identity_role::body, ""});
      const int begin= depth < scope.size () ? scope[depth] :
        depth == 0 ? root_begin : 0;
      const int end= depth < scope.size () ? begin + 1 : N(source);
      for (int i= begin; i < end; ++i) {
        where.push_back (i);
        visit (source[i], child_role::content, true, depth + 1);
        where.pop_back ();
      }
      return;
    }
    const auto contract= roles_for (source, descriptors, resolve, where, contexts, recover);
    if (contract.role == semantic_role::data) return;
    if (contract.role == semantic_role::enunciation)
      candidates.push_back ({where, identity_role::enunciation, contract.category});
    else if (contract.role == semantic_role::heading)
      candidates.push_back ({where, identity_role::heading, contract.category});
    else if (paragraph || context == child_role::body)
      candidates.push_back ({where, identity_role::paragraph, contract.category});
    const int begin= depth < scope.size () ? scope[depth] : 0;
    const int end= depth < scope.size () ? begin + 1 : N(source);
    for (int i= begin; i < end; ++i) {
      where.push_back (i);
      auto child= contract.children[i];
      if (context == child_role::inline_content && child == child_role::content)
        child= child_role::inline_content;
      visit (source[i], child, false, depth + 1);
      where.pop_back ();
    }
  }

public:
  identity_planner (const contracts::contract_scope& value, const role_resolver& resolver,
                    limits limit, source_contract_preparation prepare= {},
                    missing_macro_policy missing= {}):
    descriptors (value), resolve (resolver), contexts (std::move (prepare)),
    recover (std::move (missing)), budget {limit} {}
  std::vector<identity_request> inspect (const tree& body, source_path selected= {},
                                         int first_root_child= 0) {
    scope= std::move (selected);
    root_begin= first_root_child;
    const tree* target= &body;
    for (int index: scope) {
      if (!is_compound (*target) || index < 0 || index >= N(*target))
        fail (scope, issue::invalid_path, "Identity planning scope is not in the source");
      target= &(*target)[index];
    }
    visit (body, child_role::body, false, 0);
    return std::move (candidates);
  }
};

source_path_classification classify_source_path_impl (
    const tree& body, const source_path& selected, const contracts::contract_scope& descriptors,
    const role_resolver& resolve, limits budget,
    const source_contract_preparation& contexts) {
  source_path_classification result;
  try {
    const tree* current= &body;
    child_role context= child_role::body;
    source_path prefix;
    for (std::size_t depth= 0;; ++depth) {
      if (depth > budget.maximum_depth)
        fail (prefix, issue::resource_limit,
              "Source path exceeds depth budget");
      if (context == child_role::data || excluded (*current)) return result;

      if (depth == selected.size ()) {
        if (is_compound (*current) && !is_func (*current, DOCUMENT)) {
          const auto contract= roles_for (*current, descriptors, resolve, prefix, contexts);
          if (contract.role == semantic_role::data) return result;
        }
        result.content= true;
        return result;
      }

      const int index= selected[depth];
      if (!is_compound (*current) || index < 0 || index >= N(*current))
        fail (selected, issue::invalid_path,
              "Source classification path is not in the source");

      child_role next= child_role::content;
      if (is_func (*current, DOCUMENT)) {
        if (context == child_role::inline_content) {
          if (N(*current) != 1)
            fail (prefix, issue::unsupported_ambiguous_role,
                  "Multi-paragraph DOCUMENT in an inline-only slot");
          next= child_role::inline_content;
        }
      }
      else {
        const auto contract= roles_for (*current, descriptors, resolve, prefix, contexts);
        if (contract.role == semantic_role::data) return result;
        next= contract.children[index];
        if (context == child_role::inline_content &&
            next == child_role::content)
          next= child_role::inline_content;
      }
      if (next == child_role::data) return result;
      prefix.push_back (index);
      current= &(*current)[index];
      context= next;
    }
  }
  catch (const failure& problem) {
    result.diagnostics.push_back (problem.value);
    return result;
  }
}

template<typename T> T& at (T& root, const source_path& where) {
  T* current= &root;
  for (int index: where) current= &(*current)[index];
  return *current;
}

class property_validator {
  traversal_budget budget;
  std::set<const tree_rep*> active;
  std::vector<diagnostic> errors;

  void error (issue code, const std::string& key, const std::string& detail) {
    errors.push_back ({{}, key, code, detail});
  }

  void text (const std::string& value, const std::string& key) {
    if (!athena::text::valid_utf8 (value))
      error (issue::invalid_property_value, key, "Expected UTF-8 text");
  }

  void rich_text (const tree& source, const std::string& key, std::size_t depth) {
    budget.enter (depth, {}, key);
    if (is_generic (source) || L(source) == UNINIT || L(source) == RAW_DATA) {
      error (issue::unsafe_rich_text, key, "Opaque, raw or uninitialized tree is not rich text");
      return;
    }
    if (!active.insert (inside (source)).second) {
      error (issue::unsafe_rich_text, key, "Cyclic rich text");
      return;
    }
    if (const auto* metadata= node::get (source)) {
      if (!metadata->id.empty () && !node::valid_id (metadata->id))
        error (issue::invalid_id, key, "Invalid rich-text node ID");
      for (const auto& entry: metadata->properties) {
        text (entry.first, key);
        if (entry.first.empty ())
          error (issue::invalid_property_value, key, "Empty property key");
        value (entry.second, key + "/properties/" + entry.first, depth + 1);
      }
    }
    if (is_atomic (source)) text (bytes (source->label), key);
    else {
      text (bytes (as_string (L(source))), key);
      // Stored markup is inert data, not a request to resolve or execute its tag.
      for (int i= 0; i < N(source); ++i)
        rich_text (source[i], key + "/" + std::to_string (i), depth + 1);
    }
    active.erase (inside (source));
  }

  void value (const node::property& property, const std::string& key,
              std::size_t depth) {
    budget.enter (depth, {}, key);
    if (const auto* s= std::get_if<std::string> (&property.data)) text (*s, key);
    else if (const auto* n= std::get_if<double> (&property.data)) {
      if (!std::isfinite (*n)) error (issue::invalid_property_value, key, "Expected finite number");
    }
    else if (const auto* ref= std::get_if<node::reference> (&property.data)) {
      if (!node::valid_id (ref->id)) error (issue::invalid_property_value, key, "Expected UUID reference");
    }
    else if (const auto* list= std::get_if<node::property::list> (&property.data)) {
      for (std::size_t i= 0; i < list->size (); ++i)
        value ((*list)[i], key + "[" + std::to_string (i) + "]", depth + 1);
    }
    else if (const auto* dict= std::get_if<node::property::dictionary> (&property.data)) {
      for (const auto& entry: *dict) {
        text (entry.first, key);
        if (entry.first.empty ()) error (issue::invalid_property_value, key, "Empty dictionary key");
        value (entry.second, key + "/" + entry.first, depth + 1);
      }
    }
    else if (const auto* rich= std::get_if<node::rich_text> (&property.data))
      rich_text (rich->content, key, depth + 1);
  }

public:
  explicit property_validator (limits limit): budget {limit} {}

  std::vector<diagnostic> inspect (const tree& source) {
    try { athena::slides::motion::validate (source); }
    catch (const std::exception& failure) {
      error (issue::invalid_property_value, "athena:animations", failure.what ());
    }
    const bool enunciation= canonical_enunciation (source);
    const bool program= athena::program::is_program (source);
    if (enunciation && (N(source) != 1 || !is_func (source[0], DOCUMENT)))
      error (issue::invalid_body, "", "Canonical enunciation requires one DOCUMENT body");
    if (program && (N(source) != 1 || !is_func (source[0], DOCUMENT)))
      error (issue::invalid_body, "", "Canonical program requires one DOCUMENT body");
    const auto* metadata= node::get (source);
    if (metadata && !metadata->id.empty () && !node::valid_id (metadata->id))
      error (issue::invalid_id, "", "Invalid node ID");
    const auto* schema= contracts::native_fields (L(source));
    if (schema != nullptr) {
      for (const auto& [name, field]: schema->properties)
        if (field.required && (!metadata || metadata->properties.count (name) == 0))
          error (issue::missing_property, name, "Required " + schema->name + " property");
    }
    if (metadata) {
      for (const auto& entry: metadata->properties) {
        const auto* rule= schema ? schema->property (entry.first) : nullptr;
        if (rule != nullptr) {
          if (!rule->accepts_type (entry.second))
            error (issue::wrong_property_type, entry.first,
                   "Does not match " + schema->name + " property schema");
          if (rule->element_type) {
            if (const auto* list= std::get_if<node::property::list> (&entry.second.data))
              for (std::size_t i= 0; i < list->size (); ++i)
                if (contracts::type_of ((*list)[i]) != *rule->element_type)
                  error (issue::wrong_property_type,
                         entry.first + "[" + std::to_string (i) + "]",
                         "List member does not match property element schema");
          }
          if (entry.first == "kind") {
            const auto* kind= std::get_if<std::string> (&entry.second.data);
            if (kind && (kind->empty () || kind->find ('\0') != std::string::npos))
              error (issue::invalid_property_value, entry.first, "Expected nonempty kind");
          }
          if (entry.first == "language") {
            const auto* language= std::get_if<std::string> (&entry.second.data);
            if (language && (language->empty () || language->size () > 1024 ||
                             language->find ('\0') != std::string::npos))
              error (issue::invalid_property_value, entry.first,
                     "Expected nonempty language name of at most 1024 bytes");
          }
        }
        else if (entry.first == artifact_bindings_property) {
          const auto* bindings= std::get_if<node::property::dictionary> (&entry.second.data);
          if (!bindings)
            error (issue::wrong_property_type, entry.first, "Artifact bindings require a role-to-UUID dictionary");
          else for (const auto& binding: *bindings) {
            const auto* id= std::get_if<std::string> (&binding.second.data);
            if (binding.first.empty () || !id || !node::valid_id (*id))
              error (issue::invalid_property_value, entry.first + "/" + binding.first,
                     "Artifact binding requires a nonempty role and canonical UUID");
          }
        }
        else if (L(source) == SLIDE_PAGE && std::holds_alternative<node::rich_text> (entry.second.data)) {}
        else if (!is_namespaced_extension (entry.first))
          error (issue::unknown_property, entry.first, "Unknown property must be namespaced");
        value (entry.second, entry.first, 0);
      }
    }
    return std::move (errors);
  }
};

} // namespace

std::optional<role_declaration> standard_source_role (const tree& source) {
  if (athena::program::is_program (source))
    return role_declaration {
      semantic_role::content, "program", {child_role::body}};
  if (!canonical_enunciation (source))
    if (const auto* fields= contracts::native_fields (L(source))) {
      if (!contracts::native_field_shape (source)) return {};
      return native_roles (source, *fields);
    }
  const auto& registry= enunciation::standard_registry ();
  const int body= registry.body_index (source);
  if (body >= 0) {
    std::vector<child_role> children (N(source), child_role::inline_content);
    children[body]= child_role::body;
    return role_declaration {
      semantic_role::enunciation, registry.category (source),
      std::move (children)};
  }
  // Native links/transclusions are source content, but their locator payloads
  // are data rather than nested source objects. This explicit contract is
  // needed by both ordinary v2 identity activation and offline migration; DRD
  // argument accessibility alone cannot distinguish those identities.
  if ((is_func (source, HLINK, 2) || is_compound (source, "hlink", 2)))
    return role_declaration {
      semantic_role::content, "",
      {child_role::inline_content, child_role::data}};
  if ((is_func (source, TRANSCLUDE, 1) ||
       is_compound (source, "transclude", 1)) ||
      (is_func (source, TRANSCLUDE, 4) ||
       is_compound (source, "transclude", 4)))
    return role_declaration {
      semantic_role::content, "",
      std::vector<child_role> (N(source), child_role::data)};
  // Standard title metadata aggregators are persisted source structure. Their
  // variable-arity layout is rendered through Scheme EXTERN callbacks, so DRD
  // inference cannot recover physical child roles without executing Scheme.
  // The children themselves are source content (titles, authors, abstracts,
  // classification fields, etc.) and must remain traversable for nested source
  // identities during offline migration.
  if (is_compound (source, "doc-data") ||
      is_compound (source, "author-data") ||
      is_compound (source, "abstract-data"))
    return role_declaration {
      semantic_role::content, "",
      std::vector<child_role> (N(source), child_role::content)};
  // Title/author/abstract fields are authored source payloads.  Several of
  // these macros are rendered through externals or style helpers, so their DRD
  // child type may remain unknown even though the argument is retained source.
  if (is_compound (source, "doc-title", 1) ||
      is_compound (source, "doc-subtitle", 1) ||
      is_compound (source, "doc-author", 1) ||
      is_compound (source, "doc-misc", 1) ||
      is_compound (source, "doc-date", 1) ||
      is_compound (source, "doc-note", 1) ||
      is_compound (source, "doc-running-title", 1) ||
      is_compound (source, "doc-running-author", 1) ||
      is_compound (source, "author-name", 1) ||
       is_compound (source, "author-affiliation", 1) ||
       is_compound (source, "author-misc", 1) ||
       is_compound (source, "author-note", 1) ||
       is_compound (source, "abstract", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::content}};
  // Standard small-caps person(body) and framed(body) formatting preserve
  // exactly one authored source child. The former may occur within doc-data,
  // whose external rendering is not a source-entry execution path; the latter
  // can contain a nested DOCUMENT. Neither is an opaque data argument.
  if (is_compound (source, "person", 1) ||
      is_compound (source, "framed", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::content}};
  if (is_compound (source, "author-name-affiliation", 2))
    return role_declaration {
      semantic_role::content, "",
      {child_role::content, child_role::content}};
  if (is_compound (source, "author-email", 1) ||
      is_compound (source, "author-homepage", 1) ||
      is_compound (source, "doc-title-options"))
    return role_declaration {
      semantic_role::content, "",
      std::vector<child_role> (N(source), child_role::data)};
  // Auxiliary section containers persist the channel/name wrapper in source,
  // but their last child is only an empty placeholder; generated content is a
  // derived view, never an authored subtree. The channel selector
  // is data as well; only the optional explicit display name is source content.
  if (is_compound (source, "table-of-contents", 2) ||
      is_compound (source, "the-index", 2) ||
      is_compound (source, "the-glossary", 2) ||
      is_compound (source, "list-of-figures", 2) ||
      is_compound (source, "list-of-tables", 2))
    return role_declaration {
      semantic_role::content, "",
      {child_role::data, child_role::data}};
  if (is_compound (source, "table-of-contents*", 3) ||
      is_compound (source, "the-index*", 3) ||
      is_compound (source, "the-glossary*", 3))
    return role_declaration {
      semantic_role::content, "",
      {child_role::data, child_role::inline_content, child_role::data}};
  // Legacy presentation wrapper: the first argument is box/style data and the
  // second argument is the displayed inline source expression.
  if (is_compound (source, "bbox*", 2))
    return role_declaration {
      semantic_role::content, "",
      {child_role::data, child_role::inline_content}};
  // Historical postfix binomial notation may persist as n<choose|k>; the
  // current style aliases CHOOSE to the two-argument BINOM macro, so DRD arity
  // no longer describes this one-argument source form.  Its sole argument is
  // authored inline math content.
  if (is_compound (source, "choose", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::inline_content}};
  // The *alignat family stores a column-count/layout argument followed by the
  // authored mathematical table body.  The style macro definitions preserve
  // exactly this (ncol, body) shape.
  if (is_compound (source, "alignat", 2) ||
      is_compound (source, "alignat*", 2) ||
      is_compound (source, "alignedat", 2) ||
      is_compound (source, "alignedat*", 2))
    return role_declaration {
      semantic_role::content, "",
      {child_role::data, child_role::content}};
  // Math presentation primitives mix source expressions with structural
  // operator/delimiter descriptors.  The latter may themselves be structured
  // trees, so source identity planning must classify them by primitive
  // semantics instead of DRD value type or edit accessibility.
  if (is_func (source, AROUND, 3) || is_func (source, VAR_AROUND, 3))
    return role_declaration {
      semantic_role::content, "",
      {child_role::data, child_role::content, child_role::data}};
  if (is_func (source, BIG_AROUND, 2))
    return role_declaration {
      semantic_role::content, "",
      {child_role::data, child_role::content}};
  if (is_func (source, BIG, 1) || is_func (source, LPRIME, 1) ||
      is_func (source, RPRIME, 1) || is_func (source, LEFT) ||
      is_func (source, MID) || is_func (source, RIGHT))
    return role_declaration {
      semantic_role::content, "",
      std::vector<child_role> (N(source), child_role::data)};
  if (is_func (source, LONG_ARROW) && (N(source) == 2 || N(source) == 3)) {
    std::vector<child_role> children (N(source), child_role::content);
    children[0]= child_role::data;
    return role_declaration {semantic_role::content, "", std::move (children)};
  }
  // Legacy TeX imports may retain mathllap as a one-argument transparent
  // presentation wrapper around authored mathematical content.
  if (is_compound (source, "mathllap", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::inline_content}};
  // Legacy TeX imports retain RAISE as [vertical offset, math content].
  // The offset is layout data; the second argument is authored inline source.
  if (is_compound (source, "raise", 2))
    return role_declaration {
      semantic_role::content, "",
      {child_role::data, child_role::inline_content}};
  // Legacy TeX KERN carries only a spacing/length expression.
  if (is_compound (source, "kern", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::data}};
  // Legacy math sources may use capitalized Big for a one-token large
  // delimiter.  Its sole argument names the delimiter and is not source text.
  if (is_compound (source, "Big", 1) && is_atomic (source[0]))
    return role_declaration {
      semantic_role::content, "", {child_role::data}};
  // One historical Obsidian blockquote representation used the literal tag
  // ">" with [source, body, link title, locator].  Accept only that exact
  // persisted shape: the quote body is source structure, while its locator is
  // data.  Other unknown ">" forms remain rejected.
  if (is_compound (source, ">", 4) && is_func (source[1], DOCUMENT) &&
      is_atomic (source[3]))
    return role_declaration {
      semantic_role::content, "",
      {child_role::inline_content, child_role::body,
       child_role::inline_content, child_role::data}};
  // Materials citations persist structural identifiers/options together with a
  // regenerable rendering cache.  None of these payload children are source
  // objects; identity belongs to the citation/list wrapper in the document.
  if (is_compound (source, "material-cite-item", 3) ||
      is_compound (source, "material-citation", 2) ||
      is_compound (source, "referenced-materials", 3))
    return role_declaration {
      semantic_role::content, "",
      std::vector<child_role> (N(source), child_role::data)};
  // Balloon macros carry two authored content trees followed by presentation
  // alignment settings.  Style evaluation may leave the second content slot
  // untyped, but the macro definitions preserve both x and y as source.
  if (is_compound (source, "hover-balloon", 4) ||
      is_compound (source, "hover-balloon*", 4) ||
      is_compound (source, "popup-balloon", 4) ||
      is_compound (source, "popup-balloon*", 4) ||
      is_compound (source, "focus-balloon", 4) ||
      is_compound (source, "help-balloon", 4))
    return role_declaration {
      semantic_role::content, "",
      {child_role::content, child_role::content,
       child_role::data, child_role::data}};
  // TABULAR is a presentation wrapper around a persisted TFORMAT/TABLE source
  // subtree; the wrapper does not make that table derived data.
  if (is_compound (source, "tabular", 1) ||
      is_compound (source, "tabular*", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::content}};
  if (is_compound (source, "matrix*", 1) ||
      is_compound (source, "matrix", 1) ||
      is_compound (source, "bmatrix", 1) ||
      is_compound (source, "Bmatrix", 1) ||
      is_compound (source, "det", 1) ||
      is_compound (source, "choice", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::content}};
  if (is_compound (source, "description-paragraphs", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::body}};
  if (is_compound (source, "item*", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::inline_content}};
  if (is_compound (source, "stack", 1))
    return role_declaration {
      semantic_role::content, "", {child_role::content}};
  return {};
}

identity_result assign_detached_source_ids (
    const tree& body, const contracts::contract_scope& descriptors, const role_resolver& roles,
    const identity_allocator& allocate, limits budget,
    const source_contract_preparation& contexts, const missing_macro_policy& recover) {
  identity_result result;
  try {
    if (!is_func (body, DOCUMENT))
      fail ({}, issue::invalid_body, "Expected extracted DOCUMENT body");
    for (int i= 0; i < N(body); ++i)
      if (tagged (body[i], "body") || tagged (body[i], "TeXmacs"))
        fail ({i}, issue::invalid_body, "Extract the body from the file envelope first");
    auto reserved= identity_audit (budget).inspect (body, &result.owners);
    const auto candidates= identity_planner (descriptors, roles, budget, contexts, recover).inspect (body);
    std::vector<assigned_identity> pending;
    for (const auto& request: candidates) {
      if (!node::id (at (body, request.where)).empty ()) continue;
      if (!allocate) fail (request.where, issue::allocation_failed, "Missing caller-provided allocator");
      std::string id;
      try { id= allocate (request); }
      catch (const std::exception& error) {
        fail (request.where, issue::allocation_failed, error.what ());
      }
      if (!node::valid_id (id)) fail (request.where, issue::invalid_id, "Allocator returned invalid UUID");
      if (!reserved.insert (id).second) fail (request.where, issue::duplicate_id, id);
      pending.push_back ({request, std::move (id)});
      result.owners[request.where].insert (pending.back ().id);
    }
    tree output= copy (body);
    for (const auto& assignment: pending) {
      tree& target= at (output, assignment.request.where);
      node::metadata metadata;
      if (const auto* existing= node::get (target)) metadata= *existing;
      metadata.id= assignment.id;
      node::set (target, metadata);
    }
    result.body= std::move (output);
    result.assigned= std::move (pending);
  }
  catch (const failure& problem) { result.diagnostics.push_back (problem.value); }
  catch (const std::exception& error) {
    result.diagnostics.push_back ({{}, "", issue::invalid_metadata, error.what ()});
  }
  return result;
}

source_path_classification classify_source_path (
    const tree& body, const source_path& where, const contracts::contract_scope& descriptors,
    const role_resolver& roles, limits budget,
    const source_contract_preparation& contexts) {
  return classify_source_path_impl (body, where, descriptors, roles, budget, contexts);
}

namespace {
bool within (const source_path& parent, const source_path& child) {
  return parent.size () <= child.size () && std::equal (parent.begin (), parent.end (), child.begin ());
}
path native_path (const source_path& value) {
  path result;
  for (auto i= value.rbegin (); i != value.rend (); ++i) result= path (*i, result);
  return result;
}
}

std::vector<diagnostic> source_identity_state::initialize (const tree& body, limits budget) {
  ready= false;
  try {
    if (!is_func (body, DOCUMENT)) fail ({}, issue::invalid_body, "Expected extracted DOCUMENT body");
    std::map<source_path, std::set<std::string>> next;
    identity_audit (budget).inspect (body, &next);
    std::map<std::string, source_path> indexed;
    for (const auto& entry: next)
      for (const auto& id: entry.second) indexed.emplace (id, entry.first);
    owners= std::move (next); locations= std::move (indexed);
    committed_children.clear ();
    committed_children.reserve (N(body));
    for (int i=0; i<N(body); ++i) committed_children.push_back (copy (body[i]));
    committed_header= copy (node_header (body));
    dirty= source_path {}; ++revision; ready= true;
  }
  catch (const failure& problem) { return {problem.value}; }
  catch (const std::exception& error) { return {{{}, "", issue::invalid_metadata, error.what ()}}; }
  return {};
}

void source_identity_state::adopt_complete_assignment (const tree& body,
    std::map<source_path, std::set<std::string>> validated_owners,
    std::set<std::string> unresolved) {
  std::map<std::string, source_path> indexed;
  for (const auto& [where, ids]: validated_owners)
    for (const auto& id: ids)
      if (!indexed.emplace (id, where).second)
        throw std::logic_error ("Assigned identity baseline contains duplicate IDs");
  owners= std::move (validated_owners);
  unresolved_macros= std::move (unresolved);
  locations= std::move (indexed);
  committed_children.clear ();
  committed_children.reserve (N(body));
  for (int i=0; i<N(body); ++i) committed_children.push_back (copy (body[i]));
  committed_header= copy (node_header (body));
  dirty.reset ();
  ++revision;
  ready= true;
}

std::vector<diagnostic> source_identity_state::initialize_complete (
    const tree& body, const contracts::contract_scope& descriptors, const role_resolver& roles,
    limits budget, const source_contract_preparation& contexts) {
  auto errors= initialize (body, budget);
  if (!errors.empty ()) return errors;
  const auto plan= prepare (body, descriptors, roles, {}, budget, contexts);
  if (!plan.ok ()) {
    ready= false;
    return plan.diagnostics;
  }
  // No allocator was supplied: success proves there are no missing IDs, so
  // the census built by initialize() already describes this exact baseline.
  dirty.reset ();
  return {};
}

void source_identity_state::observe (modification mod) {
  if (!ready || applying || mod->k == MOD_SET_CURSOR) return;
  source_path affected;
  for (path p= root (mod); !is_nil (p); p= p->next) affected.push_back (p->item);
  if (!dirty) dirty= std::move (affected);
  else {
    std::size_t common= 0;
    while (common < dirty->size () && common < affected.size () && (*dirty)[common] == affected[common])
      ++common;
    dirty->resize (common);
  }
  ++revision;
}

identity_edit_plan source_identity_state::prepare (const tree& body, const contracts::contract_scope& descriptors,
    const role_resolver& roles, const identity_allocator& allocate, limits budget,
    const source_contract_preparation& contexts) const {
  identity_edit_plan plan;
  plan.revision= revision;
  try {
    if (!ready) fail ({}, issue::invalid_metadata, "Source identity index is not initialized");
    if (!is_func (body, DOCUMENT)) fail ({}, issue::invalid_body, "Expected extracted DOCUMENT body");
    if (!dirty) return plan;
    plan.scope= *dirty;
    int first_changed= 0;
    const bool same_root_header= !dirty->empty () ||
      node_header (body) == committed_header;
    if (dirty->empty () && same_root_header)
      while (first_changed < N(body) &&
             first_changed < int (committed_children.size ()) &&
             body[first_changed] == committed_children[first_changed])
        ++first_changed;
    const bool suffix= dirty->empty () && same_root_header && first_changed>0;
    const int begin= suffix ? first_changed : 0;
    if (suffix) plan.root_suffix_begin= begin;
    // Classify the ancestry first, validating the selected path before access.
    // A structural edit may revisit a macro that was missing on load. Always
    // prefer its real contract if a style change has since supplied one.
    const auto recovered= [this] (const std::string& name, const source_path&) {
      return unresolved_macros.contains (name);
    };
    const auto candidates= identity_planner (descriptors, roles, budget, contexts, recovered)
      .inspect (body, *dirty, begin);
    std::map<source_path, std::set<std::string>> local;
    std::set<std::string> reserved;
    if (suffix) {
      for (int i=begin; i<N(body); ++i) {
        std::map<source_path, std::set<std::string>> child_owners;
        auto child_ids= identity_audit (budget).inspect (body[i], &child_owners);
        for (const auto& id: child_ids)
          if (!reserved.insert (id).second)
            fail ({i}, issue::duplicate_id, id);
        for (auto& [where, ids]: child_owners) {
          source_path absolute {i};
          absolute.insert (absolute.end (), where.begin (), where.end ());
          local.emplace (std::move (absolute), std::move (ids));
        }
      }
    }
    else reserved= identity_audit (budget).inspect (at (body, *dirty), &local);
    for (auto& entry: local) {
      source_path owner= *dirty;
      owner.insert (owner.end (), entry.first.begin (), entry.first.end ());
      for (const auto& id: entry.second) {
        auto existing= locations.find (id);
        if (existing != locations.end () &&
            (suffix ? (existing->second.empty () || existing->second.front () < begin) :
                      !within (*dirty, existing->second)))
          fail (owner, issue::duplicate_id, id);
      }
      plan.owners.emplace (std::move (owner), std::move (entry.second));
    }
    for (const auto& candidate: candidates) {
      const tree& target= at (body, candidate.where);
      if (!node::id (target).empty ()) continue;
      if (!allocate) fail (candidate.where, issue::allocation_failed, "Missing caller-provided allocator");
      std::string id;
      try { id= allocate (candidate); }
      catch (const std::exception& error) { fail (candidate.where, issue::allocation_failed, error.what ()); }
      if (!node::valid_id (id)) fail (candidate.where, issue::invalid_id, "Allocator returned invalid UUID");
      if (locations.count (id) || !reserved.insert (id).second)
        fail (candidate.where, issue::duplicate_id, id);
      tree header= node_header (target);
      node::metadata metadata;
      if (const auto* previous= node::get (header)) metadata= *previous;
      metadata.id= id;
      node::set (header, metadata);
      plan.changes.push_back (mod_set_metadata (native_path (candidate.where), header));
      if (!within (*dirty, candidate.where)) {
        auto previous= owners.find (candidate.where);
        if (previous != owners.end ()) plan.owners[candidate.where]= previous->second;
      }
      plan.owners[candidate.where].insert (id);
      plan.assigned.push_back ({candidate, std::move (id)});
    }
  }
  catch (const failure& problem) { plan.diagnostics.push_back (problem.value); }
  catch (const std::exception& error) {
    plan.diagnostics.push_back ({{}, "", issue::invalid_metadata, error.what ()});
  }
  if (!plan.ok ()) { plan.changes.clear (); plan.assigned.clear (); plan.owners.clear (); }
  return plan;
}

void source_identity_state::apply (tree& body, const identity_edit_plan& plan) {
  if (!ready || !plan.ok () || plan.revision != revision ||
      (dirty && plan.scope != *dirty))
    throw std::logic_error ("Stale or invalid source identity plan");
  if (!dirty) return;
  applying= true;
  try {
    for (const auto& change: plan.changes) ::apply (body, change);
    auto i= owners.lower_bound (plan.root_suffix_begin ?
      source_path {*plan.root_suffix_begin}: *dirty);
    while (i != owners.end () &&
           (plan.root_suffix_begin ? (!i->first.empty () &&
              i->first.front () >= *plan.root_suffix_begin): within (*dirty, i->first))) {
      for (const auto& id: i->second) locations.erase (id);
      i= owners.erase (i);
    }
    for (const auto& entry: plan.owners) {
      owners[entry.first]= entry.second;
      for (const auto& id: entry.second) locations[id]= entry.first;
    }
    // These are deep snapshots, not shared tree handles. Recopying every root
    // child here made even a last-paragraph keystroke clone the entire document.
    // A non-root modification cannot change its root siblings; insert/remove
    // at the DOCUMENT level instead reports an empty dirty path and uses the
    // first unchanged-prefix boundary computed during prepare().
    if (!plan.scope.empty () && N(body) == int (committed_children.size ())) {
      const int changed= plan.scope.front ();
      committed_children[changed]= copy (body[changed]);
    }
    else {
      const int begin= plan.root_suffix_begin.value_or (0);
      committed_children.resize (N(body));
      for (int j= begin; j<N(body); ++j)
        committed_children[j]= copy (body[j]);
    }
    committed_header= copy (node_header (body));
    dirty.reset (); ++revision; applying= false;
  }
  catch (...) { applying= false; ready= false; throw; }
}

std::vector<diagnostic> source_identity_state::cancelled (const tree& body, limits budget) {
  auto errors= initialize (body, budget);
  if (errors.empty ()) dirty.reset ();
  return errors;
}

bool is_namespaced_extension (const std::string& name) {
  const auto separator= name.find (':');
  if (separator == std::string::npos || separator == 0 || separator + 1 == name.size () ||
      name.find (':', separator + 1) != std::string::npos) return false;
  for (std::size_t i= 0; i < name.size (); ++i) {
    if (i == separator) continue;
    const unsigned char c= name[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return false;
  }
  return true;
}

std::vector<diagnostic> validate_node_properties (
    const tree& source, limits budget) {
  try { return property_validator (budget).inspect (source); }
  catch (const failure& problem) { return {problem.value}; }
  catch (const std::exception& error) {
    return {{{}, "", issue::invalid_metadata, error.what ()}};
  }
}

prepared_property_edit prepare_property_edit (
    const tree& scope, const source_path& where, const property_edit& edit,
    limits budget) {
  prepared_property_edit result;
  try {
    if (where.size () > budget.maximum_depth)
      fail (where, issue::resource_limit, "Property edit path exceeds depth budget");
    tree target= scope;
    path location;
    for (int index: where) {
      if (!is_compound (target) || index < 0 || index >= N(target))
        fail (where, issue::invalid_path, "Property edit target no longer exists");
      target= target[index];
      location= location * path (index);
    }
    if (is_generic (target) || L(target) == UNINIT)
      fail (where, issue::invalid_metadata, "Cannot edit properties of opaque or uninitialized data");
    node::metadata metadata;
    if (const auto* old= node::get (target)) metadata= *old;
    const auto writable= [&] (const std::string& key) {
      if (key == "id" || key == "uuid" || key == artifact_bindings_property)
        fail (where, issue::protected_property, "Identity is not an editable property", key);
    };
    std::set<std::string> removed;
    for (const auto& key: edit.remove) {
      writable (key);
      if (key.empty () || !removed.insert (key).second || edit.set.count (key))
        fail (where, issue::invalid_property_value, "Ambiguous property removal", key);
      metadata.properties.erase (key);
    }
    for (const auto& entry: edit.set) {
      writable (entry.first);
      metadata.properties.insert_or_assign (entry.first, entry.second);
    }
    if (edit.ensure_id && metadata.id.empty ()) metadata.id= node::new_id ();

    // Preserve physical child indices and avoid copying the body for metadata
    // validation. node::set owns copies of any incoming rich property trees.
    tree candidate= is_atomic (target) ? tree (target->label) : tree (L(target), N(target));
    if (is_compound (target))
      for (int i= 0; i < N(target); ++i) candidate[i]= target[i];
    node::set (candidate, metadata);
    result.diagnostics= validate_node_properties (candidate, budget);
    for (auto& error: result.diagnostics) error.where= where;
    if (!result.ok ()) return result;
    const auto mod= mod_set_metadata (location, candidate);
    // clean_apply copies only the ancestor spine. Audit occurrences, not
    // tree_rep addresses: sharing the same annotated child twice is a conflict.
    identity_audit (budget).inspect (clean_apply (scope, mod));
    result.id= metadata.id;
    if (!node::equal_metadata (target, candidate)) result.change= mod;
  }
  catch (const failure& problem) { result.diagnostics.push_back (problem.value); }
  catch (const std::exception& error) {
    result.diagnostics.push_back ({where, "", issue::invalid_metadata, error.what ()});
  }
  return result;
}

tree property_header (const tree& source) {
  tree header= is_atomic (source) ? tree ("") : tree (L(source), 0);
  node::copy_metadata (source, header);
  return header;
}

prepared_property_edit prepare_property_replacement (
    const tree& scope, const source_path& where, const tree& expected,
    const tree& desired, limits budget) {
  const auto reject= [&] (issue code, const char* message) {
    prepared_property_edit result;
    result.diagnostics.push_back ({where, "", code, message});
    return result;
  };
  if (where.size () > budget.maximum_depth)
    return reject (issue::resource_limit, "Property target exceeds depth budget");
  tree target= scope;
  for (int index: where) {
    if (!is_compound (target) || index < 0 || index >= N(target))
      return reject (issue::invalid_path, "Property edit target no longer exists");
    target= target[index];
  }
  if (property_header (target) != expected)
    return reject (issue::stale_properties, "Node properties changed while the editor was open");
  if (L(desired) != L(expected) || node::id (desired) != node::id (expected) ||
      (is_atomic (desired) ? desired->label != "" : N(desired) != 0))
    return reject (issue::protected_property, "A property edit cannot change the node type, UUID or body");
  const node::property::dictionary empty;
  const auto* before= node::get (expected);
  const auto* after= node::get (desired);
  const auto& old_values= before ? before->properties : empty;
  const auto& new_values= after ? after->properties : empty;
  property_edit delta;
  for (const auto& item: old_values)
    if (!new_values.count (item.first)) delta.remove.push_back (item.first);
  for (const auto& item: new_values) {
    auto old= old_values.find (item.first);
    if (old == old_values.end () || !node::equal (old->second, item.second))
      delta.set.emplace (item.first, item.second);
  }
  return prepare_property_edit (scope, where, delta, budget);
}

prepared_property_edit prepare_artifact_binding (
    const tree& scope, const source_path& where, const std::string& role,
    const std::string& artifact_uuid, const std::string& source_uuid,
    limits budget) {
  prepared_property_edit result;
  try {
    if (role.empty ())
      fail (where, issue::invalid_property_value,
            "Artifact binding role must not be empty",
            artifact_bindings_property);
    if (!node::valid_id (artifact_uuid))
      fail (where, issue::invalid_property_value,
            "Artifact binding requires a canonical UUID",
            artifact_bindings_property + std::string ("/") + role);
    if (!source_uuid.empty () && !node::valid_id (source_uuid))
      fail (where, issue::invalid_id,
            "Artifact source identity must be a canonical UUID");
    if (where.size () > budget.maximum_depth)
      fail (where, issue::resource_limit,
            "Artifact binding path exceeds depth budget");

    tree target= scope;
    path location;
    for (int index: where) {
      if (!is_compound (target) || index < 0 || index >= N(target))
        fail (where, issue::invalid_path,
              "Artifact binding target no longer exists");
      target= target[index];
      location= location * path (index);
    }
    if (is_generic (target) || L(target) == UNINIT)
      fail (where, issue::invalid_metadata,
            "Cannot bind an artifact to opaque or uninitialized data");

    node::metadata metadata;
    if (const auto* old= node::get (target)) metadata= *old;
    if (metadata.id.empty ())
      metadata.id= source_uuid.empty () ? node::new_id () : source_uuid;
    else if (!source_uuid.empty () && metadata.id != source_uuid)
      fail (where, issue::invalid_id,
            "Artifact source identity changed during binding");

    node::property::dictionary bindings;
    auto existing_property= metadata.properties.find (artifact_bindings_property);
    if (existing_property != metadata.properties.end ()) {
      const auto* existing=
        std::get_if<node::property::dictionary> (&existing_property->second.data);
      if (!existing)
        fail (where, issue::wrong_property_type,
              "Artifact bindings require a role-to-UUID dictionary",
              artifact_bindings_property);
      bindings= *existing;
    }
    auto bound= bindings.find (role);
    if (bound != bindings.end ()) {
      const auto* id= std::get_if<std::string> (&bound->second.data);
      if (!id || *id != artifact_uuid)
        fail (where, issue::protected_property,
              "Artifact role is already bound to another artifact UUID",
              artifact_bindings_property + std::string ("/") + role);
    }
    else bindings.emplace (role, node::property (artifact_uuid));
    metadata.properties[artifact_bindings_property]=
      node::property (std::move (bindings));

    tree candidate= is_atomic (target) ? tree (target->label) :
                                         tree (L(target), N(target));
    if (is_compound (target))
      for (int i=0; i<N(target); ++i) candidate[i]= target[i];
    node::set (candidate, metadata);
    result.diagnostics= validate_node_properties (candidate, budget);
    for (auto& problem: result.diagnostics) problem.where= where;
    if (!result.ok ()) return result;
    result.id= metadata.id;
    // A no-op binding cannot introduce an identity conflict elsewhere. Keep
    // local validation, but do not audit the whole document on each keystroke.
    if (node::equal_metadata (target, candidate)) return result;
    const auto mod= mod_set_metadata (location, candidate);
    identity_audit (budget).inspect (clean_apply (scope, mod));
    result.change= mod;
  }
  catch (const failure& problem) { result.diagnostics.push_back (problem.value); }
  catch (const std::exception& error) {
    result.diagnostics.push_back (
      {where, artifact_bindings_property, issue::invalid_metadata, error.what ()});
  }
  return result;
}

} // namespace athena::document_node
