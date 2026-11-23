
/******************************************************************************
* MODULE     : edit_dynamic.hpp
* DESCRIPTION: Main routines for the modification of dynamic content
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef EDIT_DYNAMIC_H
#define EDIT_DYNAMIC_H
#include "Editor/editor.hpp"
#include <vector>
#include <optional>

class edit_dynamic_rep: virtual public editor_rep {
  double hybrid_mark= 0;
  path hybrid_selection_start, hybrid_selection_end;
  tree hybrid_owner;
  struct hybrid_draft { tree input, selection; };
  std::vector<hybrid_draft> hybrid_drafts;
  std::optional<bool> source_mode_during_edit;
  std::shared_ptr<const evaluation_environment_checkpoint> macro_environment;
  struct pending_hybrid_activation {
    std::uint64_t token, source_epoch;
    path caret, first, last;
    bool with_args_hint, queued= false;
    std::optional<command> resolved;
  };
  std::optional<pending_hybrid_activation> pending_activation;
  std::uint64_t next_activation_token= 0;
  bool pending_activation_current ();
  std::shared_ptr<const evaluation_environment_checkpoint> macro_invocation_context ();
  void go_to_argument (path p, bool start_flag,
    const evaluation_environment_checkpoint& prepared);
  bool make_compound (tree_label l, int n, path replace_input);
  void finish_hybrid (bool accepted= false);
  bool activate_latex (bool report_error, const std::optional<command>& resolved);
  void activate_hybrid (bool with_args_hint, const std::optional<command>& resolved);
public:
  edit_dynamic_rep ();
  ~edit_dynamic_rep () override;

  bool in_source () override;
  path find_dynamic (path p) override;

  void make_compound (tree_label l, int n) override;
  bool make_compound (tree_label l, int n,
    const std::shared_ptr<const evaluation_environment_checkpoint>& context) override;
  void activate () override;

  void go_to_argument (path p, bool start_flag) override;
  void insert_argument (path p, bool forward) override;
  void insert_argument (bool forward) override;
  void remove_empty_argument (path p, bool forward) override;
  void remove_argument (path p, bool forward) override;
  void remove_argument (bool forward) override;

  void back_monolithic (path p) override;
  void back_general (path p, bool forward) override;
  void back_in_general (tree t, path p, bool forward) override;

  void make_with (string var, string val) override;
  void insert_with (path p, string var, tree val) override;
  void remove_with (path p, string var) override;
  void back_in_with (tree t, path p, bool forward) override;

  void make_mod_active (tree_label l) override;
  void insert_style_with (path p, string var, string val);
  void make_style_with (string var, string val) override;

  void make_hybrid () override;
  void make_native_math_block (bool grid) override;
  bool convert_native_math_block_to_grid () override;
  bool hybrid_name_context () override;
  bool hybrid_keypress (string key) override;
  bool prepare_hybrid () override;
  void choose_hybrid (string name, bool activate) override;
  bool activate_latex () override;
  bool activate_latex (bool report_error);
  void activate_hybrid (bool with_args_hint) override;
  void prepare_pending_hybrid_activation () override;
  void resume_pending_hybrid_activation (std::uint64_t token) override;
  void activate_symbol () override;

  bool make_return_before () override;
  bool make_return_after () override;
  void ensure_trailing_proof_paragraph () override;
};

#endif // defined EDIT_DYNAMIC_H
