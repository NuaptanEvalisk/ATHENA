
/******************************************************************************
* MODULE     : modifier.hpp
* DESCRIPTION: a modifier box modifies the behaviour of another box
*              as to cursor movements etc. , but displays in the same way
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef MODIFIER_H
#define MODIFIER_H
#include "Typesetting/boxes.hpp"

class modifier_box_rep: public box_rep {
public:
  box b;

  modifier_box_rep (path ip, box b);
  ~modifier_box_rep () override;

  int       subnr () override;
  box       subbox (int i) override;
  void      display (renderer ren) override;
  operator  tree () override;
  void      broadcast (tree t, rectangles& rs) override;
  tree      message (tree t, SI x, SI y, rectangles& rs) override;
  void      loci (SI x, SI y, SI delta, list<string>& ids, rectangles& rs) override;
  void      collect_page_numbers (hashmap<string,tree>& h, tree page) override;
  path      find_tag (string name) override;

  path            find_box_path (SI x, SI y, SI delta,
                                         bool force, bool & found) override;
  path            find_lip () override;
  path            find_rip () override;
  path            find_left_box_path () override;
  path            find_right_box_path () override;
  path            find_box_path (path p, bool& found) override;
  path            find_tree_path (path bp) override;
  cursor          find_cursor (path bp) override;
  selection       find_selection (path lbp, path rbp) override;
  gr_selections   graphical_select (SI x, SI y, SI dist) override;
  gr_selections   graphical_select (SI x1, SI y1, SI x2, SI y2) override;

  double    left_slope () override;
  double    right_slope () override;
  SI        left_correction () override;
  SI        right_correction () override;
  SI        lsub_correction () override;
  SI        lsup_correction () override;
  SI        rsub_correction () override;
  SI        rsup_correction () override;
  SI        sub_lo_base (int level) override;
  SI        sub_hi_lim  (int level) override;
  SI        sup_lo_lim  (int level) override;
  SI        sup_lo_base (int level) override;
  SI        sup_hi_lim  (int level) override;
  SI        wide_correction (int mode) override;
  std::optional<SI> top_accent_attachment () override;
  std::optional<SI> math_script_kern (
    athena::text::math_kern_corner corner, SI height) override;
  void      get_bracket_extents (SI& lo, SI& hi) override;

};

#endif // defined MODIFIER_H
