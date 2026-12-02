/******************************************************************************
* MODULE     : env_enunciation.cpp
* DESCRIPTION: Source-preserving native enunciation title and body presentation
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Typesetting/enunciation_presentation.hpp"
#include "Document/Model/slide_outline.hpp"
#include "convert.hpp"
#include "Domains/Knowledge/enunciation_slots.hpp"
#include "math_tree_v3.hpp"
#include "observer.hpp"
#include "Typesetting/prooftrack_presentation.hpp"
#include "Domains/Knowledge/prooftrack_kinds.hpp"
#include <set>

namespace {

namespace node= athena::node;
namespace en= athena::enunciation;

string text (const std::string& s) {
  return string (s.data (), static_cast<int> (s.size ()));
}

template<typename T> const T* property (const tree& t, const char* key) {
  const auto* metadata= node::get (t);
  if (!metadata) return nullptr;
  auto found= metadata->properties.find (key);
  return found == metadata->properties.end () ? nullptr :
    std::get_if<T> (&found->second.data);
}

tree append (tree left, tree right, string separator= " ") {
  if (left == "") return right;
  if (right == "") return left;
  return tree (CONCAT, left, separator, right);
}

bool presentation_primitive (tree_label label) {
  switch (label) {
  case DOCUMENT: case CONCAT: case TABLE: case ROW: case CELL:
  case FRAC: case SQRT: case RSUB: case RSUP: case LSUB: case LSUP:
  case ABOVE: case BELOW: case WIDE: case VAR_WIDE: case NEG:
  case AROUND: case VAR_AROUND: case BIG_AROUND:
  case LEFT: case MID: case RIGHT: case BIG: case NAMED_SYMBOL:
    return true;
  default: return false;
  }
}

bool formatting_variable (const string& name) {
  static const std::set<string> allowed {
    "mode", "font", "font-family", "font-series", "font-shape", "font-size",
    "font-base-size", "color", "math-font", "math-font-family",
    "math-font-series", "math-font-shape", "math-display"
  };
  return allowed.count (name) != 0;
}

tree rich (const tree& source, int depth) {
  // Property storage has stricter traversal budgets. This also protects direct
  // callers; a rejected display is not a destructive source normalization.
  if (depth > 128) return tree ("[structured title depth exceeded]");
  if (is_atomic (source)) return tree (source->label);
  if (athena::math_v3::valid_native_math (source)) {
    switch (L(source)) {
    case DELIMITED: case MATH_MIDDLE: case BIG_OPERATOR: case MATH_SCRIPTS:
    case MATH_ACCENT: case MATH_ANNOTATION: case MATH_LONG_ARROW:
    case MATH_GRID: case MATH_BLOCK: case MATH_VARIANT: case MATH_SYMBOL: {
      tree result (L(source), N(source));
      if (const auto* original= node::get (source)) {
        auto metadata= *original;
        metadata.id.clear ();
        node::set (result, metadata);
      }
      for (int i=0; i<N(source); ++i) result[i]= rich (source[i], depth+1);
      return result;
    }
    default: break;
    }
  }
  // Label lookup is a read-only document reference, not an arbitrary macro
  // invocation supplied by a property. Keep historical proof-of references.
  if ((is_func (source, REFERENCE, 1) || is_func (source, PAGEREF, 1)) &&
      is_atomic (source[0])) {
    tree value= is_func (source, PAGEREF) ?
      tree (GET_BINDING, tree (source[0]->label), "1") :
      tree (GET_BINDING, tree (source[0]->label));
    return tree (HLINK, value, "#" * source[0]->label);
  }
  if (presentation_primitive (L(source))) {
    tree result (L(source), N(source));
    for (int i= 0; i < N(source); ++i) result[i]= rich (source[i], depth + 1);
    return result;
  }
  if (is_func (source, WITH) && N(source) >= 3 && (N(source) & 1)) {
    bool safe= true;
    for (int i= 0; i + 1 < N(source); i+= 2)
      safe= safe && is_atomic (source[i]) && is_atomic (source[i + 1]) &&
        formatting_variable (source[i]->label);
    if (safe) {
      tree result (WITH, N(source));
      for (int i= 0; i + 1 < N(source); ++i) result[i]= tree (source[i]->label);
      result[N(source) - 1]= rich (source[N(source) - 1], depth + 1);
      return result;
    }
  }
  if (N(source) == 1) {
    const string tag= as_string (L(source));
    string variable, value;
    if (tag == "math") { variable= "mode"; value= "math"; }
    else if (tag == "text") { variable= "mode"; value= "text"; }
    else if (tag == "strong") { variable= "font-series"; value= "bold"; }
    else if (tag == "em" || tag == "emphasize") {
      variable= "font-shape"; value= "italic";
    }
    else if (tag == "verbatim") { variable= "font-family"; value= "tt"; }
    if (variable != "")
      return tree (WITH, variable, value, rich (source[0], depth + 1));
  }
  // Never evaluate arbitrary macros, computed bindings, external calls, labels,
  // or activation escapes from a property. Preserve the original stored tree.
  return tree (tree_to_scheme (source));
}

tree label_text (edit_env_rep* env, const en::registry& registry,
                 const tree& source, const en::render_metadata* render) {
  if (render && !render->text.empty () && env->provides (text (render->text)))
    return compound (text (render->text));
  auto display= registry.display_name (source);
  return tree (text (display.empty () ? registry.kind_name (source) : display));
}

} // namespace

tree native_enunciation_rich_text (const tree& source) { return rich (source, 0); }

tree native_slide_macro (edit_env_rep* env, const tree& source) {
  const auto kind= athena::slides::kind (source);
  const bool editing= env->editing_enunciation_id == node::id (source) &&
    !node::id (source).empty () && env->get_string (PAGE_PRINTED) != "true";
  const athena::slides::reader read= [env] (string key) {
    return env->provides (key) ? env->read (key) : tree (UNINIT);
  };
  const auto type= athena::slides::definition (kind, read);
  tree layout (as_tree_label (text (type.layout)));
  for (const auto& field: type.fields) {
    const auto& key= field.key;
    if (!athena::slides::field_visible (source, key)) {
      layout << tree ("");
      continue;
    }
    tree value= rich (athena::slides::value (source, field, read), 0);
    if (editing) {
      tree slot= compound ("render-slide-field", text (key),
        value == "" ? tree (WITH, "font-shape", "italic", text (field.label)) : value);
      value= tree (LOCUS, tree (ID, en::title_slot_id (node::id (source), key, 0)), slot);
    }
    layout << value;
  }
  tree body (ARG, "body");
  if (kind == "outline") {
    tree entries= read ("slide-outline-entries"), lines (DOCUMENT);
    const bool all= athena::slides::flag (source, "athena:outline-content-titles");
    std::vector<int> counters;
    for (int i=0; is_tuple (entries) && i<N(entries); ++i) {
      const tree e= entries[i];
      if (!all && e[3] == "true") continue;
      counters.resize (as_int (e[1]));
      ++counters.back ();
      string number;
      int depth= 0;
      for (int n: counters) if (n) {
        number << as_string (n) << ".";
        ++depth;
      }
      lines << compound ("render-slide-outline-entry", as_string (depth - 1),
        tree (HLINK, tree (CONCAT, number * " ", e[0]), "#" * e[4]->label));
    }
    lines << body;
    body= lines;
  }
  layout << body;
  if (env->get_string (PAGE_PRINTED) == "true" && !node::id (source).empty ())
    layout= tree (SURROUND, tree (LABEL, "athena-slide-" * text (node::id (source))), "", layout);
  // The generated page owns layout only. ARG retains the source body path;
  // omitting kind prevents the presentation wrapper from expanding again.
  tree page (SLIDE_PAGE, tree (DOCUMENT, layout));
  if (const auto* background= property<std::string> (source, "background"))
    node::edit (page)->properties["background"]= node::property (*background);
  return tree (MACRO, "body", page);
}

static string enunciation_counter (edit_env_rep* env, const tree& source) {
  const auto& registry= en::standard_registry ();
  const auto* definition= registry.definition (source);
  const auto* render= registry.rendering (source);
  string counter= definition ? text (definition->kind) : string ("enunciation");
  if (!env->provides ("next-" * counter) || !env->provides ("the-" * counter))
    counter= render ? text (render->counter) : string ("theorem-env");
  if (counter == "") counter= "theorem-env";
  return counter;
}

tree native_enunciation_number (edit_env_rep* env, const tree& source) {
  const string counter= enunciation_counter (env, source);
  return env->provides ("the-" * counter) ? env->exec (compound ("the-" * counter)) : tree ("");
}

tree native_enunciation_macro (edit_env_rep* env, const tree& source) {
  if (!en::is_canonical (source)) return tree (_ERROR, "Malformed enunciation");
  const auto& properties= node::get (source)->properties;
  if ((properties.count ("attribution") && !property<node::property::list> (source, "attribution")) ||
      (properties.count ("year") && !property<std::string> (source, "year")))
    return tree (_ERROR, "Malformed enunciation title properties");
  const auto& registry= en::standard_registry ();
  const auto* definition= registry.definition (source);
  const auto* render= registry.rendering (source);
  const bool definition_title= definition && definition->kind == "definition";
  const bool complete= render && render->title_mode == "complete";
  const bool subject= render && render->title_mode == "subject";
  const bool editing= en::editable_title (source) &&
    !env->editing_enunciation_id.empty () &&
    env->editing_enunciation_id == node::id (source) &&
    env->get_string (PAGE_PRINTED) != "true";
  tree name= "";
  for (const auto& value: en::names (source))
    name= append (name, rich (value, 0), ", ");
  const tree displayed_name= definition_title && name != "" ?
    tree (WITH, "athena-radioactive-links-suppressed", "true", name) : name;
  tree heading= complete ? displayed_name : label_text (env, registry, source, render);
  tree advance= "";
  const string kind= definition ? text (definition->kind) : string ("enunciation");
  const bool numbered= *property<bool> (source, "numbered") && !complete;
  if (numbered) {
    const string counter= enunciation_counter (env, source);
    if (counter != "" && env->provides ("next-" * counter) &&
        env->provides ("the-" * counter)) {
      advance= compound ("next-" * counter);
      tree number= compound ("the-" * counter);
      if (render && !render->number_format.empty () &&
          env->provides (text (render->number_format)))
        heading= compound (text (render->number_format), number);
      else if (definition && env->provides (kind * "-numbered"))
        heading= compound (kind * "-numbered", heading, number);
      else heading= append (heading, env->provides ("env-number") ?
                            compound ("env-number", number) : number);
    }
    else heading= append (heading, tree (_ERROR, "Missing enunciation counter"));
  }
  else if (!complete && definition && env->provides (kind * "-unnumbered"))
    heading= compound (kind * "-unnumbered", heading);

  if (!complete && env->get_string ("athena-radioactive-links-in-transclusion") == "true")
    heading= tree (WITH, "athena-radioactive-links-suppressed", "true", heading);

  tree details= "";
  if (!complete) {
    if (subject) heading= append (heading, displayed_name);
    else details= displayed_name;
  }
  if (const auto* authors= property<node::property::list> (source, "attribution")) {
    tree names= "";
    for (const auto& author: *authors) {
      const auto* value= std::get_if<node::rich_text> (&author.data);
      if (!value) return tree (_ERROR, "Malformed enunciation attribution");
      names= append (names, rich (value->content, 0), ", ");
    }
    details= append (details, names, "; ");
  }
  if (const auto* year= property<std::string> (source, "year")) {
    if (definition_title) {
      if (!year->empty ())
        details= append (details, tree (CONCAT, "(", text (*year), ")"));
    }
    else details= append (details, tree (text (*year)), ", ");
  }
  if (editing) {
    const char* keys[]= {"name", definition_title ? "attribution" : "year",
                        definition_title ? "year" : "attribution"};
    for (const auto* key: keys) {
      auto values= en::title_fields (source, key);
      if (values.empty ()) values.emplace_back ("");
      const auto colors= en::title_slot_style (key);
      for (std::size_t i=0; i<values.size (); ++i) {
        tree content= rich (values[i], 0);
        if (content == "" || content == tree (DOCUMENT, ""))
          content= tree (WITH, "color", colors.foreground,
                        "font-shape", "italic", tree (colors.label));
        content= tree (RESIZE, content,
          "0fn", "1b", tree (MAXIMUM, "1r", "1.5fn"), "1t");
        tree style (WITH, "font-series", "medium", "font-shape", "right");
        style << "athena-radioactive-links-suppressed" << "true"
              << "color" << "#222222" << "ornament-color" << colors.background
              << "ornament-border" << "1px" << "ornament-hpadding" << "0.35fn"
              << "ornament-vpadding" << "0.05fn" << "ornament-shape" << "classic"
              << "ornament-sunny-color" << colors.foreground
              << "ornament-shadow-color" << colors.foreground
              << tree (ORNAMENT, content);
        heading= append (heading, tree (LOCUS,
          tree (ID, en::title_slot_id (node::id (source), key, i)), style));
      }
    }
  }
  else if (details != "")
    heading= append (heading, definition_title ? details : tree (CONCAT, "(", details, ")"));
  // Proof/solution targets associate margin tracks rather than hyperlinking
  // their visible labels. Other explicitly targeted
  // enunciations retain their existing title navigation behavior.
  const bool proof_endpoint= athena::prooftrack::proof_kind (
    std::string_view (kind.data (), N(kind)));
  if (!proof_endpoint)
    if (const auto* target= property<node::reference> (source, "target"))
      heading= tree (HLINK, heading, "tmfs://wikilink/" * text (target->id));

  if (prooftrack_screen_scope::active () && env->get_string (PAGE_PRINTED) != "true" &&
      athena::prooftrack::endpoint_kind (
        std::string_view (kind.data (), N(kind)))) {
    const auto* target= property<node::reference> (source, "target");
    auto id= node::id (source);
    if (id.empty ())
      if (const auto* origin= property<node::reference> (source, "athena:prooftrack-source"))
        id= origin->id;
    if (!id.empty ()) {
      nlohmann::json endpoint {
        {"id", id}, {"target", proof_endpoint && target ? target->id : ""},
        {"proof", proof_endpoint},
        {"transclusion", env->get_string ("prooftrack-transclusion") == "true"},
        {"title", std::string (kind.data (), N(kind))}
      };
      tree attached= source;
      const string occurrence= as_string (obtain_ip (attached));
      endpoint["occurrence"]= std::string (occurrence.data (), N(occurrence));
      endpoint["path"]= nlohmann::json::array ();
      if (ip_attached (obtain_ip (attached)))
        for (path p= reverse (obtain_ip (attached)); !is_nil (p); p= p->next)
          endpoint["path"].push_back (p->item);
      if (name != "") {
        string title= tree_as_string (name);
        endpoint["title"]= std::string (title.data (), N(title));
      }
      tree body= tree (WITH, LOCUS_COLOR, env->read (LOCUS_COLOR),
        VISITED_COLOR, env->read (VISITED_COLOR), heading);
      heading= tree (WITH, LOCUS_COLOR, "preserve", VISITED_COLOR, "preserve",
        tree (LOCUS, tree (ID, "prooftrack:" * text (endpoint.dump ())), body));
    }
  }

  tree body (ARG, "body");
  tree presented;
  if (render && render->body_only && env->provides (text (render->style))) {
    presented= compound (text (render->style), body);
    if (numbered || name != "" || details != "" || property<node::reference> (source, "target"))
      presented= tree (SURROUND, append (heading, tree (" "), "."), "", presented);
  }
  else {
    string style= render ? text (render->style) : string ("render-remark");
    if (!env->provides (style)) style= "render-enunciation";
    if (env->provides (style)) presented= compound (style, heading, body);
    else presented= tree (SURROUND, append (heading, tree (" "), "."), "", body);
  }
  if (advance != "" && env->get_string ("html-export") == "true") {
    // exec_assign returns the assignment it just performed. During HTML
    // expansion this would leak an executable tree into the visible body and
    // be (correctly) rejected by the strict HTML converter. Perform the
    // counter effect here, retaining the increment for the following title,
    // without manufacturing a visible ASSIGN output node.
    (void) env->exec (advance);
  }
  else if (advance != "") presented= tree (SURROUND, advance, "", presented);
  return tree (MACRO, "body", tree (DOCUMENT, presented));
}
