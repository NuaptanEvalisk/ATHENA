// Plain immutable timing data shared by the GUI and AUDMAP workers.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace athena::rehearsal {
struct page {
  int number= 0, level= 0;
  std::string id, title;
  std::vector<std::string> steps;
};
struct visit {
  int page;
  std::int64_t duration= 0;
  std::vector<std::int64_t> steps;
};
struct report {
  std::vector<page> pages;
  std::vector<visit> visits;
  bool complete= false;
};
struct page_times {
  std::int64_t duration= 0, section= 0;
  std::vector<int> visits;
  std::vector<std::int64_t> steps;
};
struct snapshot: report {
  std::vector<page_times> times;
  std::vector<std::int64_t> starts;
  std::int64_t total= 0, slide_time= 0;
  int slides= 0, seen= 0;
  explicit snapshot (report data);
};
struct result {
  int minutes= 0;
  std::shared_ptr<const snapshot> run;
};
result latest (std::uint64_t actor);
void set_target (std::uint64_t actor, int minutes);
void publish (std::uint64_t actor, report data);
void close (std::uint64_t actor);
}
