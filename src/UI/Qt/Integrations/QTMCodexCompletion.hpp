#ifndef QTM_CODEX_COMPLETION_HPP
#define QTM_CODEX_COMPLETION_HPP

#include "array.hpp"
#include "command.hpp"
#include "string.hpp"
#include <functional>
#include <string>
#include <vector>

void qtm_codex_initialize_models (string bridge, string home);
void qtm_codex_completion_options (const string& bridge, const string& home,
  std::function<void (std::vector<std::string>)> completed);
void qtm_ask_ai (std::string bridge, std::string home, std::string selection,
  std::vector<std::string> images, std::function<void (std::string)> completed);
void qtm_codex_run_completion_async (
  string bridge, string home, string input, string output, string model,
  string effort, string service_tier, string web_search,
  array<string> image_paths, command callback);

#endif // QTM_CODEX_COMPLETION_HPP
