// Read-only AUDM resources over a pinned rehearsal, not the Qt report widget.
#include "Interop/Adapters/interop_buffers.hpp"
#include "Interop/Adapters/interop_document.hpp"
#include "Interop/Engine/traversal.hpp"
#include "App/Runtime/buffer_name_catalog.hpp"
#include "App/Runtime/rehearsal.hpp"

namespace athena::interop {
namespace {
namespace timing= athena::rehearsal;
enum class part { report, slide, visit };

value steps (const timing::page& page, const std::vector<std::int64_t>& durations) {
  auto result= value::array ();
  for (std::size_t i=0; i<durations.size (); ++i)
    result.push_back ({{"index", i}, {"name", page.steps[i]}, {"duration_ms", durations[i]}});
  return result;
}

value slide_data (const timing::snapshot& run, std::size_t i) {
  const auto& page= run.pages[i];
  const auto& times= run.times[i];
  value data {{"index", i}, {"kind", page.level ? "cover" : "slide"}, {"level", page.level},
              {"title", page.title}, {"duration_ms", times.duration},
              {"visit_count", times.visits.size ()}, {"steps", steps (page, times.steps)}};
  if (!page.id.empty ()) data["id"]= page.id;
  if (page.level) data["section_duration_ms"]= times.section;
  else data["number"]= page.number;
  return data;
}

value visit_data (const timing::snapshot& run, std::size_t i) {
  const auto& visit= run.visits[i];
  return {{"index", i}, {"slide_index", visit.page}, {"start_ms", run.starts[i]},
          {"duration_ms", visit.duration}, {"steps", steps (run.pages[visit.page], visit.steps)}};
}

class rehearsal_resource final: public resource {
public:
  const std::uint64_t actor;
  const timing::result result;
  const part kind;
  const std::size_t index;

  rehearsal_resource (std::uint64_t actor, timing::result result, part kind= part::report,
                      std::size_t index= 0):
    actor (actor), result (std::move (result)), kind (kind), index (index) {}
  std::string type () const override {
    return kind == part::slide ? "rehearsal-slide" :
           kind == part::visit ? "rehearsal-visit" : "rehearsal";
  }
  std::string identity () const override {
    return "buffer:" + std::to_string (actor) + ":" + type () + ":" + std::to_string (index);
  }
  value properties () const override {
    const auto& run= result.run;
    value data;
    if (kind == part::slide) data= slide_data (*run, index);
    else if (kind == part::visit) data= visit_data (*run, index);
    else {
      data= {{"available", bool (run)}, {"target_ms", result.minutes*60000LL}};
      if (run) data.update ({{"complete", run->complete}, {"duration_ms", run->total},
        {"slide_count", run->slides}, {"visited_slide_count", run->seen},
        {"entry_count", run->pages.size ()}, {"visit_count", run->visits.size ()},
        {"average_slide_ms", run->seen ? run->slide_time/run->seen : 0}});
    }
    data["type"]= type ();
    data["buffer_id"]= actor;
    data["name"]= kind == part::report ? "rehearsal" :
      kind == part::slide ? run->pages[index].title : std::to_string (index);
    return data;
  }
  value inspect () const override {
    const value simple {{"parameters", value::object ()}};
    value commands {{"inspect", simple}, {"get", simple}};
    if (kind == part::report) commands["summary"]= simple;
    return commands;
  }
  operation_result operate (const std::string& command, const value& parameters) const override {
    if (!parameters.is_object () || !parameters.empty ())
      return {"INVALID_ARGUMENT", "This command takes no parameters"};
    bool open= false;
    for (const auto& entry: published_buffer_metadata ())
      if (entry.second.actor_id == actor) open= true;
    if (!open) return {"STALE", "Buffer has closed"};
    if (command == "inspect") return {"OK", inspect ()};
    if (command != "get" && !(kind == part::report && command == "summary"))
      return {"UNKNOWN_COMMAND", command};
    auto data= properties ();
    if (kind == part::report && command == "get" && result.run) {
      const auto& run= *result.run;
      auto slides= value::array (), visits= value::array ();
      for (std::size_t i=0; i<run.pages.size (); ++i) slides.push_back (slide_data (run, i));
      for (std::size_t i=0; i<run.visits.size (); ++i) visits.push_back (visit_data (run, i));
      data["slides"]= std::move (slides);
      data["visits"]= std::move (visits);
    }
    return {"OK", std::move (data)};
  }
};

class rehearsal_resolver_rep final: public resolver {
public:
  resolver_outcome resolve (const resolution_request& req, resolution_output& out) const override {
    if (!req.basepoint) return resolver_outcome::irrelevant;
    auto base= std::dynamic_pointer_cast<const rehearsal_resource> (req.basepoint->accessor);
    if (!base) return resolver_outcome::irrelevant;
    auto state= std::dynamic_pointer_cast<const traversal> (req.state);
    if (state && !state->domain.empty () && state->domain != "rehearsal")
      return resolver_outcome::irrelevant;
    if (state && state->step == traversal::phase::candidate)
      return visit_candidate (req, *state, out, base->kind == part::report);
    const auto& run= base->result.run;
    if (!run) return resolver_outcome::miss;
    auto offset= req.offset;
    const auto& first= req.selectors.at (offset);
    // Only an explicit /source crosses into the live document. A recursive
    // report query must not fan out into the document a second time.
    if (base->kind == part::slide && !state && first.type == selector::kind::name &&
        first.name == "source") {
      if (!first.positions.empty ()) throw std::invalid_argument ("Select children after /source");
      auto source= read_only_slide (base->actor, run->pages[base->index].id);
      if (!source) return resolver_outcome::miss;
      out.publish (std::move (source), offset+1);
      return resolver_outcome::resolved;
    }
    if (base->kind != part::report) return resolver_outcome::miss;
    part collection= part::report;
    if (!state && first.type == selector::kind::name) {
      if (first.name != "slides" && first.name != "visits") return resolver_outcome::miss;
      collection= first.name == "slides" ? part::slide : part::visit;
      if (!first.positions.empty ()) throw std::invalid_argument ("Use /slides/[index] or /visits/[index]");
      if (++offset == req.selectors.size ()) return resolver_outcome::miss;
    }
    const auto& s= req.selectors.at (offset);
    auto budget= state ? state->budget : std::make_shared<traversal_budget> (s.limits);
    if (!s.positions.empty () && (collection == part::report || s.type != selector::kind::index))
      throw std::invalid_argument ("Use /slides/[index] or /visits/[index]");
    for (auto kind: {part::slide, part::visit}) {
      if (collection != part::report && collection != kind) continue;
      const auto count= kind == part::slide ? run->pages.size () : run->visits.size ();
      auto child= [&] (std::size_t i) {
        return std::make_shared<rehearsal_resource> (base->actor, base->result, kind, i);
      };
      if (s.type == selector::kind::index) {
        for (auto i: s.positions)
          if (i < count && !req.stopped.load ()) out.publish (child (i), offset+1);
      }
      else for (std::size_t i=0; i<count; ++i) {
        if (traversal_stopped (req, *budget, out)) break;
        publish_candidate (out, child (i), offset, budget, state ? state->depth+1 : 1, "rehearsal");
      }
    }
    return out.branches.empty () ? resolver_outcome::miss : resolver_outcome::resolved;
  }
};
}

binding buffer_rehearsal (std::uint64_t id) {
  return std::make_shared<rehearsal_resource> (id, rehearsal::latest (id));
}
std::shared_ptr<const resolver> rehearsal_resolver () {
  return std::make_shared<rehearsal_resolver_rep> ();
}
}
