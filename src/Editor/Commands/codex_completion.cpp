// Copyright (C) 2026 ATHENA contributors. GPL-3.0-or-later.
#include "Editor/Commands/codex_completion.hpp"
#include "Editor/editor.hpp"
#include "native_interfaces.hpp"
#include "native_context.hpp"
#include "Domains/Vault/vault.hpp"
#include "Domains/Knowledge/enunciation_model.hpp"
#include "Document/Convert/Generic/conversion_executor.hpp"
#include "analyze.hpp"
#include "file.hpp"
#include "boot.hpp"
#include "tree_traverse.hpp"
#include "node_metadata.hpp"
#include "App/Runtime/buffer_actor.hpp"
#include "App/Runtime/execution_context.hpp"
#include "Document/Model/compound_edit_batch.hpp"
#include "Document/Convert/Xml/document_file_codec.hpp"
#include "App/Runtime/buffer_name_catalog.hpp"
#include "new_buffer.hpp"
#include "new_window.hpp"
#include "QTMCodexCompletion.hpp"
#include "qt_utilities.hpp"
#include <filesystem>
#include <memory>
#include <utility>
#include <vector>
#include <QThreadPool>

namespace {
struct selection_figures {
  editor_rep& owner;
  string uuid= vault_generate_uuid ();
  array<url> files;
  std::vector<std::pair<string, string>> markers;
  bool transferred= false;

  explicit selection_figures (editor ed): owner (*ed.operator-> ()) {}
  ~selection_figures () {
    if (!transferred)
      for (int i=0; i<N(files); ++i) remove (files[i]);
  }

  tree visit (tree node) {
    if (is_atomic (node)) return copy (node);
    if (athena::enunciation::is_canonical (node)) {
      const auto type= athena::enunciation::standard_registry ().display_name (node);
      tree heading (CONCAT, string (type.c_str ()));
      for (const auto& key: {"name", "attribution"}) {
        bool first= true;
        for (const auto& field: athena::enunciation::title_fields (node, key)) {
          heading << tree (first ? " " : ", ") << visit (field);
          first= false;
        }
      }
      const auto& properties= athena::node::get (node)->properties;
      const auto year= properties.find ("year");
      if (year != properties.end ())
        if (const auto* value= std::get_if<std::string> (&year->second.data); value && !value->empty ())
          heading << tree (" (") << tree (string (value->c_str ())) << tree (")");
      return tree (DOCUMENT, tree (WITH, "font-series", "bold", heading), visit (node[0]));
    }
    if (is_func (node, IMAGE) || is_func (node, GRAPHICS) ||
        is_compound (node, "commutative-diagram")) {
      const string number= as_string (markers.size () + 1);
      const string filename= "codex-fig-" * uuid * "-" * number * ".png";
      const url file= url_temp_dir () * filename;
      files << file;
      try {
        owner.print_snippet (file, node, true);
        if (exists (file)) {
          const string marker= "ATHENACODEXFIG" * replace (uuid, "-", "") * "N" * number * "PNG";
          markers.emplace_back (marker, "<" * filename * ">");
          return marker;
        }
      }
      catch (...) { std_warning << "Codex figure rendering failed" << LF; }
      remove (file);
      files= range (files, 0, N(files)-1);
    }
    tree result (L(node), N(node));
    athena::node::copy_metadata (node, result);
    for (int i= 0; i < N(node); ++i) result[i]= visit (node[i]);
    return result;
  }
};
}

static tree native_codex_prepare_selection (tree selection, bool question= false) {
  selection_figures figures (get_current_editor ());
  const tree source= figures.visit (selection);
  const conversion_options options {{"texmacs->latex:encoding", "utf-8"}};
  string latex= std::get<string> (conversion_dispatch (source, "texmacs-tree", "latex-snippet", options));
  for (const auto& marker: figures.markers) latex= replace (latex, marker.first, marker.second);
  string prompt= "Continue the following ATHENA document selection. It was exported as "
    "a LaTeX snippet. Return only the LaTeX snippet that should be inserted "
    "immediately after it: no Markdown fence, explanation, or repetition of "
    "the supplied text. Preserve its language, mathematical notation, style, "
    "and level of formality.";
  if (question)
    prompt= "Answer the user's request using the following ATHENA selection as context. "
      "The selection is a LaTeX snippet. Return your answer as a LaTeX snippet only, "
      "without Markdown fences or a document preamble. Preserve mathematical notation.";
  if (N(figures.files) != 0)
    prompt << " Figure placeholders of the form <codex-fig-UUID-N.png> refer "
      "to the attached images with matching labels. Use their visual "
      "content when continuing the document.";
  prompt << "\n\n" << latex;
  tree images (TUPLE);
  for (int i= 0; i < N(figures.files); ++i)
    images << as_string (figures.files[i], URL_SYSTEM);
  tree result (TUPLE, prompt, images);
  figures.transferred= true;
  return result;
}

namespace {
std::string text (string value) { return std::string (value.data (), N(value)); }
string native_text (const std::string& value) { return string (value.data (), value.size ()); }

void deliver_completion (athena_actor_id actor, athena_view_id view,
                        ExecutionCapabilitySet capabilities,
                        athena_continuation_id callback, bool run) {
  // A full actor mailbox must never make a process-finished GUI callback wait.
  QThreadPool::globalInstance ()->start ([=] {
    buffer_actor::submit_to (actor, actor_command_kind::resolve_native_callback,
      view, ATHENA_NO_BLOB, ATHENA_NO_BLOB, capabilities, callback, run);
  });
}

struct completion_request: std::enable_shared_from_this<completion_request> {
  std::string bridge, home, input, output, model, effort, tier, search;
  std::vector<std::string> images;
  athena_actor_id actor= 0;
  athena_view_id view= 0;
  athena_continuation_id completion= ATHENA_NO_CONTINUATION;
  ExecutionCapabilitySet capabilities= EXECUTION_CAPABILITY_NONE;

  ~completion_request () {
    std::error_code ignored;
    if (!input.empty ()) std::filesystem::remove (input, ignored);
    if (!output.empty ()) std::filesystem::remove (output, ignored);
    for (const auto& image: images) std::filesystem::remove (image, ignored);
  }

  void attach (tree node) {
    const auto* owner= current_execution_context ();
    actor= owner->actor_id;
    view= owner->view_id;
    capabilities= owner->capabilities;
    completion= owner->actor->retain_native_callback (
      [self= shared_from_this (), node] {
        self->finish (*current_execution_context ()->editor, node);
      });
  }

  void finish (editor_rep& ed, tree node) {
    const path ip= obtain_ip (node);
    if (!ip_attached (ip) || !is_compound (node, "athena-codex-thinking", 0)) return;
    tree replacement;
    string failure;
    string answer;
    if (load_string (url_system (native_text (output)), answer, false))
      failure= "Codex completion failed";
    else if (answer == "") failure= "Codex returned no completion";
    else {
      try {
        replacement= std::get<tree> (conversion_dispatch (
          answer, "latex-snippet", "texmacs-tree"));
      }
      catch (const std::exception& error) {
        failure= "Codex completion could not be imported: " * string (error.what ());
      }
    }
    if (failure != "") {
      replacement= tree (WITH, "color", "red", failure);
      ed.set_message (failure, "AI completion");
    }
    const path location= reverse (ip);
    struct positions {
      editor_rep& ed;
      std::vector<observer> values;
      ~positions () { for (auto value: values) ed.position_delete (value); }
      observer keep (path p) { observer o= ed.position_new (p); values.push_back (o); return o; }
    } tracked {ed, {}};
    const bool restore= !(location <= ed.the_path ());
    observer saved;
    if (restore) saved= tracked.keep (ed.the_path ());
    ed.go_to (ed.command_tree_start (ed.the_root (), location));
    observer insertion= tracked.keep (ed.the_path ());
    tree_assign (node, "");
    ed.go_to (ed.position_get (insertion));
    ed.insert_tree (replacement);
    if (restore) ed.go_to (ed.position_get (saved));
  }

  void completed () {
    deliver_completion (actor, view, capabilities, completion, true);
  }

  void launch () {
    struct callback: command_rep {
      std::shared_ptr<completion_request> request;
      explicit callback (std::shared_ptr<completion_request> r): request (std::move (r)) {}
      void apply () override { request->completed (); }
    };
    array<string> paths;
    for (const auto& image: images) paths << native_text (image);
    qtm_codex_run_completion_async (native_text (bridge), native_text (home),
      native_text (input), native_text (output), native_text (model), native_text (effort),
      native_text (tier), native_text (search), paths,
      command (tm_new<callback> (shared_from_this ())));
  }
};

void start_completion (bool temporary, bool custom,
                       const std::vector<std::string>& chosen= {}) {
  editor ed= get_current_editor ();
  if (!ed->selection_active_any ()) {
    ed->set_message ("Select text to continue with Codex", "AI completion");
    return;
  }
  url executable ("$ATHENA_PATH/bin/athena-codex-bridge");
  if (!exists (executable)) executable= resolve_in_path (url ("athena-codex-bridge"));
  const string bridge= concretize (executable);
  if (bridge == "") {
    ed->set_message ("Codex bridge is not installed", "AI completion");
    return;
  }
  string home= get_preference ("codex home", "");
  if (home == "") home= as_string (url ("$ATHENA_HOME_PATH/codex"), URL_SYSTEM);
  if (!headless_mode) qtm_codex_initialize_models (bridge, home);
  if (custom && chosen.empty ()) {
    if (headless_mode) return;
    const auto* owner= current_execution_context ();
    const auto actor= owner->actor_id;
    const auto view= owner->view_id;
    const auto capabilities= owner->capabilities;
    auto options= std::make_shared<std::vector<std::string>> ();
    const auto resume= owner->actor->retain_native_callback ([temporary, options] {
      start_completion (temporary, true, *options);
    });
    qtm_codex_completion_options (bridge, home,
      [actor, view, capabilities, resume, options] (std::vector<std::string> values) {
        *options= std::move (values);
        deliver_completion (actor, view, capabilities, resume, options->size () == 6);
      });
    return;
  }
  auto request= std::make_shared<completion_request> ();
  request->bridge= text (bridge);
  request->home= text (home);
  if (custom) {
    request->model= chosen[0];
    request->effort= chosen[1];
    request->tier= chosen[2];
    request->search= chosen[3] == "on" ? "live" : "disabled";
    temporary= chosen[4] == "temporary-buffer";
  }
  tree prepared= native_codex_prepare_selection (ed->selection_get ());
  for (int i= 0; i < N(prepared[1]); ++i) request->images.push_back (text (prepared[1][i]->label));
  request->input= text (as_string (url_temp (".codex-prompt"), URL_SYSTEM));
  request->output= text (as_string (url_temp (".codex-output"), URL_SYSTEM));
  if (save_string (url_system (native_text (request->input)), prepared[0]->label, false)) {
    ed->set_message ("Could not write Codex completion prompt", "AI completion");
    return;
  }
  if (!temporary) {
    ed->go_to_correct (ed->selection_get_end ());
    ed->selection_cancel ();
    tree node= compound ("athena-codex-thinking");
    ed->insert_tree (tree (DOCUMENT, "", node), path (1, 1));
    if (!ip_attached (obtain_ip (node))) {
      ed->set_message ("Could not insert AI completion placeholder", "AI completion");
      return;
    }
    request->attach (node);
    ed->go_to (ed->command_tree_end (ed->the_root (), reverse (obtain_ip (node))));
    request->launch ();
    return;
  }
  ed->selection_cancel ();
  qt_post_to_main_thread ([request] {
    get_server ()->ads_prepare_floating ();
    const url window= open_window ();
    const url name= window_to_buffer (window);
    set_title_buffer (name, "AI completion");
    switch_to_window (window);
    const auto owner= published_buffer_source (text (as_string (name)));
    athena::avd::submit_source_task (owner.first, owner.second,
      [request] (editor_rep& destination) {
        tree body= destination.the_buffer ();
        body= tree_assign (body, tree (DOCUMENT, compound ("athena-codex-thinking")));
        request->attach (body[0]);
        destination.go_to (destination.command_tree_end (destination.the_root (),
                           reverse (obtain_ip (body[0]))));
        request->launch ();
      }, [request] (std::string error) {
        if (!error.empty ()) std_warning << "Codex completion target: " << native_text (error) << LF;
      });
  });
}
}

void native_codex_completion () { start_completion (false, false); }
void native_codex_completion_new_buffer () { start_completion (true, false); }
void native_codex_completion_custom () { start_completion (false, true); }

void native_ask_ai () {
  if (headless_mode) return;
  editor ed= get_current_editor ();
  if (!ed->selection_active_any ()) return;
  url executable ("$ATHENA_PATH/bin/athena-codex-bridge");
  if (!exists (executable)) executable= resolve_in_path (url ("athena-codex-bridge"));
  const string bridge= concretize (executable);
  if (bridge == "") { ed->set_message ("Codex bridge is not installed", "Ask AI"); return; }
  string home= get_preference ("codex home", "");
  if (home == "") home= as_string (url ("$ATHENA_HOME_PATH/codex"), URL_SYSTEM);
  tree prepared= native_codex_prepare_selection (ed->selection_get (), true);
  auto files= std::make_shared<completion_request> ();
  for (int i=0; i<N(prepared[1]); ++i) files->images.push_back (text (prepared[1][i]->label));
  struct insertion_position {
    observer value;
    explicit insertion_position (observer position): value (std::move (position)) {}
    ~insertion_position () {
      tree source; int index;
      if (value->get_position (source, index)) detach_observer (source, value);
    }
  };
  auto position= std::make_shared<insertion_position> (ed->position_new (ed->selection_get_end ()));
  auto answer= std::make_shared<std::string> ();
  const auto* context= current_execution_context ();
  const auto actor= context->actor_id;
  const auto view= context->view_id;
  const auto capabilities= context->capabilities;
  const auto callback= context->actor->retain_native_callback ([position, answer] {
    editor target= get_current_editor ();
    if (answer->empty () || target->editor_command_state_snapshot ().read_only ()) return;
    tree source; int index;
    if (!position->value->get_position (source, index) || !ip_attached (obtain_ip (source))) return;
    const tree result= athena::document::decode_native_xml_bytes (
      *answer, athena::document::xml_kind::fragment).document;
    target->selection_cancel ();
    target->go_to_correct (target->position_get (position->value));
    target->insert_tree (result);
  });
  qtm_ask_ai (text (bridge), text (home), text (prepared[0]->label), files->images,
    [actor, view, capabilities, callback, answer, files] (std::string result) {
      *answer= std::move (result);
      deliver_completion (actor, view, capabilities, callback, !answer->empty ());
    });
}
