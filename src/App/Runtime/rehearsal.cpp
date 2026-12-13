#include "App/Runtime/rehearsal.hpp"
#include <mutex>
#include <unordered_map>

namespace athena::rehearsal {
namespace {
std::mutex lock;
std::unordered_map<std::uint64_t, result> reports;
}

snapshot::snapshot (report data): report (std::move (data)), times (pages.size ()) {
  for (int i=0; i<int (visits.size ()); ++i) {
    const auto& v= visits[i];
    starts.push_back (total);
    total+= v.duration;
    auto& t= times[v.page];
    t.visits.push_back (i);
    t.duration+= v.duration;
    if (t.steps.size () < v.steps.size ()) t.steps.resize (v.steps.size ());
    for (size_t s=0; s<v.steps.size (); ++s) t.steps[s]+= v.steps[s];
  }
  std::vector<int> sections;
  for (int i=0; i<int (pages.size ()); ++i) {
    if (pages[i].level) {
      while (!sections.empty () && pages[sections.back ()].level >= pages[i].level)
        sections.pop_back ();
      sections.push_back (i);
    }
    else {
      ++slides;
      if (!times[i].visits.empty ()) ++seen;
      slide_time+= times[i].duration;
    }
    for (int section: sections) times[section].section+= times[i].duration;
  }
}

result latest (std::uint64_t actor) {
  std::lock_guard guard (lock);
  auto it= reports.find (actor);
  return it == reports.end () ? result {} : it->second;
}

void set_target (std::uint64_t actor, int minutes) {
  std::lock_guard guard (lock);
  reports[actor].minutes= minutes;
}

void publish (std::uint64_t actor, report data) {
  auto run= std::make_shared<const snapshot> (std::move (data));
  std::lock_guard guard (lock);
  reports[actor].run= std::move (run);
}

void close (std::uint64_t actor) {
  std::lock_guard guard (lock);
  reports.erase (actor);
}
}
