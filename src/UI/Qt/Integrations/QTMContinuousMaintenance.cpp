/******************************************************************************
* MODULE     : QTMContinuousMaintenance.cpp
* DESCRIPTION: Revision-driven enunciation maintenance on disk and BufferActors
* COPYRIGHT  : (C) 2026 Nuaptan Felix Evalisk
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/
#include "UI/Qt/Integrations/QTMContinuousMaintenance.hpp"
#include "App/Runtime/background_workers.hpp"
#include "Domains/Knowledge/enunciation_model.hpp"
#include "Domains/Vault/vault_maintenance_internal.hpp"
#include "Domains/References/node_location_cache.hpp"
#include "Domains/References/node_reference.hpp"
#include "Document/Convert/Xml/athena_document_xml.hpp"
#include "Document/Convert/Xml/document_upgrade_file.hpp"
#include "App/Runtime/buffer_actor.hpp"
#include "App/Runtime/buffer_name_catalog.hpp"
#include "App/Runtime/buffer_state.hpp"
#include "Editor/editor.hpp"
#include "native_interfaces.hpp"
#include "node_metadata.hpp"
#include "vault.hpp"
#include "boot.hpp"
#include "UI/Qt/Integrations/QTMAudmap.hpp"
#if ATHENA_ENABLE_PLUGINS
#include "UI/Qt/Integrations/QTMPluginManager.hpp"
#endif
#include <nlohmann/json.hpp>
#include <QApplication>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace {
namespace bg= athena::background;
namespace fs= athena::filesystem;
namespace xml= athena::document;
namespace en= athena::enunciation;

// Passes consume owner-local trees. No Scheme, editor, or tree object crosses
// the worker/actor boundary; preferences are captured as native values.
bool contains_legacy_enunciation (const tree& source) {
  if (is_atomic (source) || is_func (source, MACRO) || is_func (source, XMACRO) ||
      is_func (source, QUOTE) || is_func (source, QUASI) ||
      is_func (source, QUASIQUOTE)) return false;
  const string tag= as_string (L(source));
  if (en::standard_registry ().legacy (std::string (tag.data (), N(tag)))) return true;
  for (int i=0; i<N(source); ++i)
    if (contains_legacy_enunciation (source[i])) return true;
  return false;
}
en::conversion_result enunciation_pass (const tree& source, bool number_solutions) {
  if (!contains_legacy_enunciation (source)) return {source, 0, {}};
  en::conversion_options options;
  options.numbering_preferences["number solutions"]= number_solutions;
  return en::convert_detached_source (source, options);
}

void check_conversion (const en::conversion_result& result) {
  if (!result.diagnostics.empty ())
    throw std::runtime_error (result.diagnostics.front ().tag + ": " +
                              result.diagnostics.front ().detail);
}

// Scheduling/lifecycle contention is unfinished work, not a conversion error.
struct MaintenanceDeferred { std::string reason; };

struct Reply {
  std::mutex lock;
  std::condition_variable ready;
  bool done= false;
  std::string error;
  std::string deferred;
  std::string revision;
};

using Steps= nlohmann::json;
Steps configured_steps () {
  const string saved= get_preference ("vault realtime maintenance steps");
  if (saved == "default" || saved == "")
    return Steps::array ({{{"builtin", "enunciations"}}});
  auto steps= Steps::parse (std::string (saved.data (), N(saved)));
  if (!steps.is_array ()) throw std::invalid_argument ("Maintenance order must be an array");
  for (const auto& step: steps) {
    if (!step.is_object () || (step.contains ("builtin") ? step.at ("builtin") != "enunciations" :
        !step.contains ("plugin") || !step.at ("plugin").is_string () ||
        !step.contains ("command") || !step.at ("command").is_string ()))
      throw std::invalid_argument ("Invalid realtime maintenance step");
  }
  return steps;
}

std::string revision_key (const fs::metadata& m) {
  return std::to_string (m.device) + ":" + std::to_string (m.inode) + ":" +
    std::to_string (m.size) + ":" + std::to_string (m.modified.seconds) + ":" +
    std::to_string (m.modified.nanoseconds) + ":" + std::to_string (m.changed.seconds) +
    ":" + std::to_string (m.changed.nanoseconds);
}

class Maintenance final: public QObject {
  QTimer timer;
  std::mutex lock;
  std::condition_variable wake;
  vault_context_handle context;
  bool number_solutions= false;
  Steps steps= Steps::array ({{{"builtin", "enunciations"}}});
  std::set<std::string> running_plugins;
  struct Progress {
    std::string revision, context_revision;
    std::size_t next= 0;
    bool invoked_hook= false;
  };
  std::map<std::string, Progress> progress;
  struct HookFlight {
    std::string key, file;
    std::shared_ptr<Reply> reply;
    bool retired= false;
  } hook_flight;
  std::shared_ptr<std::atomic<bool>> stopping= std::make_shared<std::atomic<bool>> (false);
  std::thread worker;

  bool current (const vault_context_handle& vault) const {
    return !stopping->load () && vault_context_is_current (vault);
  }

  std::string live (const vault_context_handle& vault, const std::string& name,
             std::uint64_t actor, std::uint64_t view, bool numbered, bool apply) {
    auto reply= std::make_shared<Reply> ();
    auto stop= stopping;
    const auto callback= actor_continuation_registry::instance ().store (
      [reply, stop, vault, name, numbered, apply] {
        std::string error;
        std::string deferred;
        try {
          if (!stop->load () && vault_context_is_current (vault)) {
            const auto* execution= current_execution_context ();
            if (!execution || !execution->actor || !execution->editor)
              throw MaintenanceDeferred {"Source view is no longer available"};
            auto* owner= execution->actor;
            auto* state= owner->current_state ();
            const string actual= as_string (owner->current_buffer_url ());
            if (std::string (actual.data (), N(actual)) != name)
              throw MaintenanceDeferred {"Source buffer was renamed"};
            if (!state->node_identities)
              throw std::runtime_error ("Source is not in node-model mode");
            const auto revision= state->storage ? state->storage->source_sha256 () : "";
            if (apply) {
              tree body= execution->editor->the_buffer ();
              auto result= enunciation_pass (body, numbered);
              check_conversion (result);
              if (result.converted) {
                if (state->read_only) throw std::runtime_error ("Source is read-only");
                if (state->node_identities->pending () || execution->editor->get_input_mode () != 0)
                  throw MaintenanceDeferred {"Waiting for the current input transaction"};
                execution->editor->archive_state ();
                execution->editor->start_editing ();
                try { tree_set_diff (body, result.source); }
                catch (...) { execution->editor->cancel_editing (); throw; }
                execution->editor->end_editing ();
              }
            }
            reply->revision= std::to_string (execution->actor_id) + ":" + revision + ":" +
              std::to_string (state->node_identities->generation ());
          }
        }
        catch (const MaintenanceDeferred& e) { deferred= e.reason; }
        catch (const std::exception& e) { error= e.what (); }
        catch (const string& e) { error.assign (e.data (), N(e)); }
        catch (...) { error= "Live enunciation maintenance failed"; }
        { std::lock_guard<std::mutex> guard (reply->lock);
          reply->error= std::move (error);
          reply->deferred= std::move (deferred); reply->done= true; }
        reply->ready.notify_one ();
      });
    if (!buffer_actor::try_submit_to (actor, actor_command_kind::run_native_continuation,
          view, ATHENA_NO_BLOB, ATHENA_NO_BLOB, EXECUTION_CAPABILITY_BUFFER, callback)) {
      actor_continuation_registry::instance ().discard (callback);
      throw MaintenanceDeferred {
        "Nonblocking actor submission unavailable (actor lifecycle or queue contention)"};
    }
    std::unique_lock<std::mutex> guard (reply->lock);
    while (!reply->done && current (vault))
      reply->ready.wait_for (guard, std::chrono::milliseconds (100));
    if (!reply->done) throw MaintenanceDeferred {"Vault changed or maintenance stopped"};
    if (!reply->error.empty ()) throw std::runtime_error (reply->error);
    if (!reply->deferred.empty ()) throw MaintenanceDeferred {reply->deferred};
    return reply->revision;
  }

  void hook (const vault_context_handle& vault, const std::string& file,
             const Steps& step, const std::string& revision) {
    const std::string key= vault->incarnation + ":" + file + ":" + step.dump ();
    if (hook_flight.reply && hook_flight.retired) {
      auto reply= hook_flight.reply;
      std::lock_guard<std::mutex> guard (reply->lock);
      if (reply->done) hook_flight= {};
      else throw MaintenanceDeferred {"Waiting for the previous configuration's plugin command"};
    }
    if (hook_flight.reply && hook_flight.key != key)
      throw MaintenanceDeferred {"Waiting for the preceding plugin hook reply"};
    if (!hook_flight.reply) {
      { std::lock_guard<std::mutex> guard (lock);
        const auto plugin= step.at ("plugin").get<std::string> ();
        if (!running_plugins.count (plugin))
          throw MaintenanceDeferred {"Plugin is not running: " + plugin}; }
      auto reply= std::make_shared<Reply> ();
      hook_flight= {key, file, reply};
      auto stop= stopping;
      QMetaObject::invokeMethod (this, [this, reply, stop, vault, file, step, revision] {
        auto finish= [reply] (std::string error) {
          { std::lock_guard<std::mutex> guard (reply->lock);
            if (reply->done) return;
            reply->error= std::move (error); reply->done= true; }
          reply->ready.notify_one ();
        };
        if (stop->load () || !vault_context_is_current (vault)) {
          finish ("Vault changed before plugin hook dispatch"); return;
        }
#if ATHENA_ENABLE_PLUGINS
        QObject* request= new QObject (this);
        try {
          auto* manager= qtm_plugin_manager ();
          if (!manager) throw std::runtime_error ("Plugin manager is unavailable");
          const auto plugin= step.at ("plugin").get<std::string> ();
          const auto ticket= manager->command (plugin, step.at ("command").get<std::string> (),
            {{"maintenance", {{"vault", vault->root.string ()}, {"incarnation", vault->incarnation},
              {"path", file}, {"revision", revision}}}});
          connect (manager, &QTMPluginManager::commandFinished, request,
            [request, plugin, ticket, finish] (QString id, quint64 generation, quint64 command,
                                              bool ok, QString result) {
              if (id.toStdString () != plugin || generation != ticket.first || command != ticket.second) return;
              finish (ok ? "" : result.toStdString ()); request->deleteLater ();
            });
          connect (manager, &QTMPluginManager::commandChannelClosed, request,
            [request, plugin, ticket, finish] (QString id, quint64 generation) {
              if (id.toStdString () != plugin || generation != ticket.first) return;
              finish ("Plugin stopped before replying to its maintenance hook"); request->deleteLater ();
            });
        }
        catch (const std::exception& e) { finish (e.what ()); request->deleteLater (); }
#else
        finish ("Plugin support is disabled in this build");
#endif
      }, Qt::QueuedConnection);
    }
    auto reply= hook_flight.reply;
    std::unique_lock<std::mutex> guard (reply->lock);
    const auto until= std::chrono::steady_clock::now () + std::chrono::seconds (2);
    while (!reply->done && current (vault) && std::chrono::steady_clock::now () < until)
      reply->ready.wait_for (guard, std::chrono::milliseconds (100));
    if (!reply->done) throw MaintenanceDeferred {"Plugin hook has not replied"};
    hook_flight= {};
    if (!reply->error.empty ()) throw std::runtime_error (reply->error);
  }

  template<class Builtin>
  std::string pipeline (const vault_context_handle& vault, const std::string& file,
                        std::string revision, const Steps& order, Builtin builtin) {
    auto& state= progress[file];
    if (state.revision.empty ()) state.context_revision= state.revision= std::move (revision);
    for (; state.next < order.size (); ++state.next) {
      if (!current (vault)) throw MaintenanceDeferred {"Vault changed or maintenance stopped"};
      const auto& step= order[state.next];
      if (!step.value ("enabled", true)) continue;
      if (step.contains ("builtin")) {
        if (step.at ("builtin") != "enunciations")
          throw std::runtime_error ("Unknown realtime maintenance pass");
        state.context_revision= builtin ();
      }
      else {
        state.invoked_hook= true;
        hook (vault, file, step, state.context_revision);
      }
    }
    // A plugin may overlap user edits. Only the initial revision has traversed
    // every hook; a later builtin's snapshot must not acknowledge those edits.
    const auto result= state.invoked_hook ? state.revision : state.context_revision;
    progress.erase (file);
    return result;
  }

  void run () {
    vault_context_handle previous;
    std::map<std::string,std::string> checked;
    Steps previous_order;
    bool previous_numbered= false;
    std::string reported_error;
    std::size_t previous_errors= 0;
    using Clock= std::chrono::steady_clock;
    struct Retry {
      Clock::time_point since= Clock::now (), reported= since;
      std::size_t attempts= 0;
    };
    std::map<std::string, Retry> retries;
    for (;;) {
      vault_context_handle vault;
      bool numbered;
      Steps order;
      { std::unique_lock<std::mutex> guard (lock);
        if (stopping->load ()) return;
        vault= context; numbered= number_solutions; order= steps; }
      if (vault != previous || order != previous_order || numbered != previous_numbered) {
        checked.clear (); previous= vault; previous_errors= 0; reported_error.clear ();
        retries.clear (); progress.clear (); hook_flight.retired= true;
        previous_order= order; previous_numbered= numbered;
      }
      if (!vault) bg::publish (bg::worker::maintenance, {});
      else try {
        bg::publish (bg::worker::maintenance,
          {bg::phase::working, 0, 0, previous_errors, "Inventory", reported_error});
        auto files= bg::inventory (vault->root, stopping.get ());
        const auto buffers= published_buffer_metadata ();
        std::size_t count= 0, errors= 0, deferred= 0;
        std::string last_error, last_deferred;
        std::set<std::string> pending;
        auto retry= [&] (const std::string& file, const std::string& reason) {
          ++deferred;
          pending.insert (file);
          auto& state= retries[file];
          ++state.attempts;
          const auto now= Clock::now ();
          const auto seconds= std::chrono::duration_cast<std::chrono::seconds> (
            now - state.since).count ();
          last_deferred= file + ": " + reason + " (" +
            std::to_string (seconds) + "s, attempts=" + std::to_string (state.attempts) + ")";
          if (now - state.reported >= std::chrono::seconds (60)) {
            athena_spdlog_info ("continuous maintenance: retry pending: " + last_deferred);
            state.reported= now;
          }
        };
        std::set<std::string> present;
        for (const auto& file: files) {
          if (!current (vault)) break;
          present.insert (file.path);
          bg::publish (bg::worker::maintenance,
            {bg::phase::working, count, files.size () + buffers.size (),
             std::max (errors, previous_errors), "Maintenance: " + file.path,
             last_error.empty () ? reported_error : last_error});
          try {
            const auto absolute= (vault->root / file.path).string ();
            if (published_buffer_source (absolute).first != ATHENA_NO_ACTOR) {
              ++count; continue;
            }
            auto known= checked.find (file.path);
            if (known != checked.end () && known->second == revision_key (file.revision)) {
              ++count; continue;
            }
            checked[file.path]= pipeline (vault, file.path, revision_key (file.revision), order, [&] {
            fs::confined_root root (vault->root);
            auto entry= root.open (file.path);
            const auto revision= entry.stat ();
            const auto bytes= entry.read (xml::codec_limits ().input_bytes);
            const auto output= maintenance_enunciation_bytes (bytes, numbered);
            if (output != bytes) {
              if (!current (vault) || published_buffer_source (absolute).first != ATHENA_NO_ACTOR) {
                throw MaintenanceDeferred {"File opened or vault changed"};
              }
              root.preserve (std::filesystem::path (".athena/maintenance/enunciations") /
                (xml::storage_bytes_fingerprint (bytes) + ".ath"), bytes);
              std::unique_lock<std::recursive_mutex> publication (document_publication_mutex (), std::defer_lock);
              if (!current (vault) || published_buffer_source (absolute).first != ATHENA_NO_ACTOR) {
                throw MaintenanceDeferred {"File opened or vault changed"};
              }
              auto replaced= root.replace (file.path, entry, revision, output, [&] {
                if (!publication.try_lock () || !current (vault) ||
                    published_buffer_source (absolute).first != ATHENA_NO_ACTOR)
                  throw MaintenanceDeferred {"File publication busy, file opened or vault changed"};
              });
              if (!replaced.directory_synced)
                throw std::runtime_error ("Converted file published but directory fsync failed");
              athena::node_location::persistent_index_wake ();
              athena::node_reference::source_changed ();
              athena_spdlog_info ("continuous maintenance: converted " + file.path);
              return revision_key (replaced.file.stat ());
            }
            return revision_key (revision);
            });
          }
          catch (const MaintenanceDeferred& e) { retry (file.path, e.reason); }
          catch (const std::exception& e) {
            ++errors; last_error= file.path + ": " + e.what ();
          }
          catch (const string& e) {
            ++errors; last_error= file.path + ": " + std::string (e.data (), N(e));
          }
          ++count;
        }
        for (const auto& buffer: buffers) {
          if (!current (vault)) break;
          ++count;
          const auto relative= std::filesystem::path (buffer.first).lexically_relative (vault->root);
          if (relative.empty () || relative.is_absolute () || *relative.begin () == ".." ||
              relative.extension () != ".ath") continue;
          bool excluded= false;
          for (const auto& part: relative)
            if (part == ".athena" || part == ".backup" || part == ".git") excluded= true;
          if (excluded || !buffer.second.actor_id) continue;
          const auto file= relative.generic_string ();
          present.insert (file);
          if (!buffer.second.source_view) {
            retry (buffer.first, "Waiting for source view");
            continue;
          }
          bg::publish (bg::worker::maintenance,
            {bg::phase::working, count-1, files.size () + buffers.size (),
             std::max (errors, previous_errors), "Maintenance: " + buffer.first,
             last_error.empty () ? reported_error : last_error});
          try {
            const auto revision= live (vault, buffer.first, buffer.second.actor_id,
                                       buffer.second.source_view, numbered, false);
            if (checked[file] == revision) continue;
            checked[file]= pipeline (vault, file, revision, order, [&] {
              return live (vault, buffer.first, buffer.second.actor_id,
                           buffer.second.source_view, numbered, true);
            });
          }
          catch (const MaintenanceDeferred& e) { retry (buffer.first, e.reason); }
          catch (const std::exception& e) { ++errors; last_error= buffer.first + ": " + e.what (); }
        }
        for (auto it= checked.begin (); it != checked.end (); )
          if (!present.count (it->first)) it= checked.erase (it); else ++it;
        for (auto it= progress.begin (); it != progress.end (); )
          if (!present.count (it->first)) it= progress.erase (it); else ++it;
        if (hook_flight.reply && !present.count (hook_flight.file)) hook_flight.retired= true;
        if (current (vault)) {
          for (auto it= retries.begin (); it != retries.end (); )
            if (!pending.count (it->first)) it= retries.erase (it); else ++it;
          reported_error= last_error;
          previous_errors= errors;
          std::string detail= last_error;
          if (deferred) {
            if (!detail.empty ()) detail += "\n";
            detail += "Pending retries: " + std::to_string (deferred) + "\n" + last_deferred;
          }
          bg::publish (bg::worker::maintenance,
            {deferred ? bg::phase::working : errors ? bg::phase::error : bg::phase::idle,
             count-deferred, count, errors, detail, last_error});
        }
      }
      catch (const std::exception& e) {
        bg::publish (bg::worker::maintenance, {bg::phase::error, 0, 0, 1, e.what ()});
      }
      catch (...) {
        bg::publish (bg::worker::maintenance,
          {bg::phase::error, 0, 0, 1, "Maintenance inventory failed"});
      }
      std::unique_lock<std::mutex> guard (lock);
      wake.wait_for (guard, std::chrono::seconds (3), [&] {
        return stopping->load () || context != vault;
      });
      if (stopping->load ()) return;
    }
  }

  void stop () {
    stopping->store (true); wake.notify_all ();
    if (worker.joinable ()) worker.join ();
    bg::publish (bg::worker::maintenance, {});
  }
public:
  explicit Maintenance (QObject* parent): QObject (parent) {
    connect (&timer, &QTimer::timeout, this, [this] {
      auto next= vault_capture_context ();
      if (next && next->node_model_version < 1) next.reset ();
      const bool numbered= get_preference ("number solutions") == "on";
      Steps order;
      try { order= configured_steps (); }
      catch (const std::exception& e) {
        bg::publish (bg::worker::maintenance, {bg::phase::error, 0, 0, 1, e.what ()});
        return;
      }
      std::set<std::string> running;
#if ATHENA_ENABLE_PLUGINS
      if (auto* manager= qtm_plugin_manager ())
        for (const auto& plugin: manager->plugins ())
          if (plugin.running && plugin.connected) running.insert (plugin.manifest.id);
#endif
      std::lock_guard<std::mutex> guard (lock);
      if (context != next) { context= std::move (next); wake.notify_one (); }
      number_solutions= numbered;
      running_plugins= std::move (running);
      if (steps != order) { steps= std::move (order); wake.notify_one (); }
    });
    connect (qApp, &QCoreApplication::aboutToQuit, this, [this] { stop (); });
    timer.start (1000);
    worker= std::thread ([this] { run (); });
  }
  ~Maintenance () override { stop (); }
};
}

void qtm_continuous_maintenance_start () {
  if (headless_mode || !qApp) return;
  static Maintenance* service= new Maintenance (qApp);
  (void) service;
}
