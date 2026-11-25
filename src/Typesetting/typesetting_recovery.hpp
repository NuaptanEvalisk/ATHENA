#ifndef ATHENA_TYPESETTING_RECOVERY_HPP
#define ATHENA_TYPESETTING_RECOVERY_HPP

#include "Typesetting/typesetter.hpp"
#include <exception>
#include <new>
#include <vector>

struct typesetting_failure {
  path address;
  tree source;
  string message;
};

// Quarantine belongs to one typesetter. Only a failed source subtree is copied;
// the normal path uses the existing whole-pass environment transaction.
class typesetting_recovery {
  typesetting_recovery* previous;
  edit_env_rep& owner;
  tree source;
  path root;
  std::vector<typesetting_failure>& failures;
  bool captured= false;
public:
  typesetting_recovery (edit_env_rep&, tree, path,
                       std::vector<typesetting_failure>&);
  ~typesetting_recovery ();
  bool take_failure ();
  const typesetting_failure* lookup (tree, path) const;
  void record (tree, path, string);
  static typesetting_recovery* active (edit_env_rep&);
};

void record_typesetting_failure (edit_env, tree, path, string);
const typesetting_failure* failed_typesetting_node (edit_env, tree, path);
box typesetting_failure_box (edit_env, tree, path);

#endif
