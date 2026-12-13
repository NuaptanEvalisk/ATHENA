// Live playback is bound to a buffer, not to the most recently focused window.
#include "Interop/Adapters/interop_buffers.hpp"
#include "App/Runtime/buffer_actor.hpp"
#include "App/Runtime/buffer_name_catalog.hpp"
#include "UI/Qt/Document/QTMSlideshowWindow.hpp"
#include <QApplication>
#include <QThread>
#include <limits>

namespace athena::interop {
namespace {

struct preparation {
  QTMSlideshowPlan plan;
  operation_result result {"STALE", "Editor view has closed"};
};

// The worker waits for one owner at a time. In particular the buffer actor
// never waits for a GUI callback while it owns the editor.
operation_result prepare (athena_actor_id id, athena_view_id view, bool current,
                          bool rehearse, int page, QTMSlideshowPlan& plan) {
  auto reply= std::make_shared<preparation> ();
  auto key= actor_continuation_registry::instance ().store ([=] {
    auto* editor= current_execution_context ()->actor->current_editor (view);
    if (!editor) return;
    try {
      reply->plan= qtm_slideshow_prepare (editor, current, rehearse, page);
      reply->result= {"OK", {}};
    }
    catch (const std::invalid_argument& e) { reply->result= {"INVALID_ARGUMENT", e.what ()}; }
    catch (const std::exception& e) { reply->result= {"ERROR", e.what ()}; }
    catch (const string& e) { reply->result= {"ERROR", std::string (e.data (), N(e))}; }
  });
  if (!buffer_actor::invoke_on (id, actor_command_kind::run_native_continuation, view,
        ATHENA_NO_BLOB, ATHENA_NO_BLOB, nullptr, EXECUTION_CAPABILITY_BUFFER, key)) {
    actor_continuation_registry::instance ().discard (key);
    return {"STALE", "Buffer has closed"};
  }
  plan= std::move (reply->plan);
  return reply->result;
}

class slideshow_resource final: public resource {
  const athena_actor_id id;
public:
  explicit slideshow_resource (athena_actor_id actor): id (actor) {}
  std::string type () const override { return "slideshow"; }
  std::string identity () const override { return "buffer:" + std::to_string (id) + ":slideshow"; }
  value properties () const override {
    return {{"type", type ()}, {"name", type ()}, {"buffer_id", id}};
  }
  value inspect () const override {
    const value launch {{"parameters", {{"page", "optional one-based playback page, including covers"},
      {"current", "optional boolean: start at editor position instead of page 1; excludes page"}}}};
    value commands {{"start", launch}, {"rehearse", launch},
      {"jump", {{"parameters", {{"page", "one-based playback page, including covers"}}}}}};
    for (const char* name: {"inspect", "get", "next", "previous", "pause", "resume", "restart_slide", "end"})
      commands[name]= {{"parameters", value::object ()}};
    return commands;
  }
  operation_result operate (const std::string& command, const value& p) const override {
    if (!inspect ().contains (command)) return {"UNKNOWN_COMMAND", command};
    const bool launch= command == "start" || command == "rehearse";
    if (!p.is_object () || p.size () > 1)
      return {"INVALID_ARGUMENT", "Expected a parameter object with at most one field"};
    int page= 0;
    bool current= false;
    if (command == "jump" || (launch && p.contains ("page"))) {
      if (!p.contains ("page") || !p["page"].is_number_integer () ||
          p["page"] < 1 || p["page"] > std::numeric_limits<int>::max ())
        return {"INVALID_ARGUMENT", "Expected a positive integer page"};
      page= p["page"].get<int> ();
    }
    else if (launch && p.contains ("current") && p["current"].is_boolean ())
      current= p["current"].get<bool> ();
    else if (!p.empty ()) return {"INVALID_ARGUMENT", "Unexpected slideshow parameters"};

    athena_view_id view= ATHENA_NO_VIEW;
    for (const auto& entry: published_buffer_metadata ())
      if (entry.second.actor_id == id) view= entry.second.source_view;
    if (view == ATHENA_NO_VIEW) return {"STALE", "Buffer has no editor view"};
    if (command == "inspect") return {"OK", inspect ()};
    auto* app= qobject_cast<QApplication*> (QCoreApplication::instance ());
    if (!app) return {"ERROR", "Desktop is not available"};
    QTMSlideshowPlan plan;
    QTMSlideshowState state;
    operation_result result;
    const auto dispatch= [&] (bool preflight) {
      QMetaObject::invokeMethod (app, [&] {
        try {
          if (preflight) {
            if (!qtm_slideshow_available (view))
              result= {"CONFLICT", "Use slideshow or paginated rendering before playback"};
            else if (qtm_slideshow_control (id, "get").active)
              result= {"CONFLICT", "This buffer is already presenting"};
            return;
          }
          state= qtm_slideshow_control (id, QString::fromStdString (command), page, view,
                                        std::move (plan));
        }
        catch (const std::invalid_argument& e) { result= {"INVALID_ARGUMENT", e.what ()}; }
        catch (const std::logic_error& e) { result= {"CONFLICT", e.what ()}; }
        catch (const std::exception& e) { result= {"ERROR", e.what ()}; }
        catch (const string& e) { result= {"ERROR", std::string (e.data (), N(e))}; }
      }, app->thread () == QThread::currentThread () ? Qt::DirectConnection : Qt::BlockingQueuedConnection);
    };
    if (launch) {
      dispatch (true);
      if (result.status != "OK") return result;
      result= prepare (id, view, current, command == "rehearse", page, plan);
      if (result.status != "OK") return result;
    }
    dispatch (false);
    if (result.status != "OK") return result;
    auto data= properties ();
    data["active"]= state.active;
    if (state.active)
      data.update ({{"page", state.page}, {"count", state.count}, {"loaded", state.loaded},
        {"step", state.step}, {"step_count", state.steps}, {"animating", state.animating},
        {"finished", state.finished}, {"rehearsal", state.rehearsal}, {"paused", state.paused},
        {"elapsed_ms", state.elapsed}, {"visit_ms", state.visit}});
    return {"OK", std::move (data)};
  }
};
}

binding buffer_slideshow (std::uint64_t id) {
  return std::make_shared<slideshow_resource> (id);
}
}
