
/******************************************************************************
* MODULE     : text.cpp
* DESCRIPTION: text boxes
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Typesetting/boxes.hpp"
#include "font.hpp"
#include "math_font.hpp"
#include "Typesetting/Boxes/construct.hpp"
#include "Typesetting/Boxes/utf8_line.hpp"
#include "colors.hpp"
#include "analyze.hpp"
#include "tm_ostream.hpp"
#include <unicode/utf8.h>
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <stdexcept>

/******************************************************************************
* Native UTF-8 text leaf: one itemized font/script/direction run
******************************************************************************/

struct utf8_text_box_rep final: box_rep {
  string source;
  int begin, end;
  font fn;
  pencil pen;
  brush bg;
  athena::text::shaping_options options;
  athena::text::shaped_text run;

  utf8_text_box_rep (path ip, string text, int first, int last, font f, pencil p,
                     athena::text::shaping_options opts, brush background):
    box_rep (ip), source (text), begin (first), end (last), fn (f), pen (p),
    bg (background), options (opts) {
    if (begin < 0 || end < begin || end > N(source))
      throw std::invalid_argument ("Invalid UTF-8 text box range");
    options.editing_carets= true;
    options.grapheme_fragments= false;
    run= fn->shape_utf8 (bytes (), begin, end, options);
    x1= min (0, run.advance_x); x2= max (0, run.advance_x);
    y1= min (fn->y1, run.ink_y1); y2= max (fn->y2, run.ink_y2);
    x3= run.ink_x1; x4= run.ink_x2;
    y3= run.ink_y1; y4= run.ink_y2;
  }

  std::string_view bytes () const {
    return {source.data (), static_cast<std::size_t> (N(source))};
  }

  // Stale positions can land inside a grapheme after an edit. Snap backwards
  // in logical order, never return a continuation byte or a detached mark.
  int snap (int relative) const {
    const auto byte= static_cast<std::size_t> (begin +
      std::clamp (relative, 0, end - begin));
    const auto at= std::upper_bound (run.carets.begin (), run.carets.end (), byte,
      [] (std::size_t b, const athena::text::text_caret& c) { return b < c.byte; });
    return static_cast<int> ((at - 1)->byte) - begin;
  }

  operator tree () override { return get_leaf_string (); }
  void display (renderer ren) override {
    if (begin == end) return;
    if (bg->get_type () != brush_none) {
      const brush previous= ren->get_background ();
      ren->set_background (bg);
      ren->clear_pattern (x1, y1, x2, y2);
      ren->set_background (previous);
    }
    ren->set_pencil (pen);
    run.draw_fixed (ren, bytes (), 0, 0);
  }
  void draw_link_ink (renderer ren, pencil ink) override {
    ren->set_pencil (ink);
    run.draw_fixed (ren, bytes (), 0, 0);
  }
  box expand_glyphs (int mode, double factor) override {
    (void) mode;
    box result= utf8_text_box (ip, source, begin, end,
                               fn->magnify (1.0 + factor, 1.0), pen, options, bg);
    result->source_boundary= source_boundary;
    return result;
  }
  double left_slope () override { return fn->slope; }
  double right_slope () override { return fn->slope; }
  SI left_correction () override { return max (0, x1 - x3); }
  SI right_correction () override {
    return run.math ? run.math->italic_correction : max (0, x4 - x2);
  }
  SI lsub_correction () override { return -left_correction (); }
  SI rsup_correction () override { return right_correction (); }
  SI wide_correction (int mode) override {
    return mode == 0 && run.carets.size () <= 2;
  }
  std::optional<SI> top_accent_attachment () override {
    if (run.math) return run.math->top_accent_attachment;
    return std::nullopt;
  }
  std::optional<SI> math_script_kern (
    athena::text::math_kern_corner corner, SI height) override {
    if (!run.math) return std::nullopt;
    return athena::text::open_type_math_kern (*run.math, corner, height);
  }
  SI sub_lo_base (int level) override {
    return fn->ysub_lo_base + (level > 0 ? fn->yshift : 0);
  }
  SI sub_hi_lim (int) override { return fn->ysub_hi_lim; }
  SI sup_lo_lim (int) override { return fn->ysup_lo_lim; }
  SI sup_lo_base (int level) override {
    return fn->ysup_lo_base - (level < 0 ? fn->yshift : 0);
  }
  SI sup_hi_lim (int) override { return fn->ysup_hi_lim; }

  path find_box_path (SI x, SI y, SI delta, bool force, bool& found) override {
    (void) y; (void) force;
    found= true;
    return path (static_cast<int> (run.hit_test (x, delta >= 0)) - begin);
  }
  path find_lip () override {
    return is_accessible (ip) ? descend (ip, begin) : ip;
  }
  path find_rip () override {
    return is_accessible (ip) ? descend (ip, end) : ip;
  }
  path find_right_box_path () override { return path (end - begin); }
  path find_box_path (path p, bool& found) override {
    found= !is_nil (p) && is_accessible (ip);
    if (!found) return path (0);
    const int absolute= std::clamp (last_item (p), begin, end);
    const int relative= snap (absolute - begin);
    found= relative + begin == last_item (p);
    return path (relative);
  }
  path find_tree_path (path bp) override {
    const int relative= snap (is_nil (bp) ? 0 : bp->item);
    return is_accessible (ip) ? reverse (descend (ip, begin + relative)) :
      reverse (descend_decode (ip, relative == end - begin ? 1 : 0));
  }
  cursor find_cursor (path bp) override {
    const int relative= snap (is_nil (bp) ? 0 : bp->item);
    cursor cu (run.caret_x (begin + relative), 0);
    cu->y1= min (y1, 0); cu->y2= max (y2, fn->yx);
    cu->slope= fn->slope;
    return cu;
  }
  selection find_selection (path lbp, path rbp) override {
    const SI left= find_cursor (lbp)->ox, right= find_cursor (rbp)->ox;
    if (left == right)
      return selection (rectangles (), find_tree_path (lbp), find_tree_path (rbp));
    return selection (rectangle (min (left, right), y1, max (left, right), y2),
                      find_tree_path (lbp), find_tree_path (rbp));
  }

  int get_type () override { return TEXT_BOX; }
  int get_leaf_left_pos () override { return begin; }
  int get_leaf_right_pos () override { return end; }
  string get_leaf_string () override { return source (begin, end); }
  font get_leaf_font () override { return fn; }
  pencil get_leaf_pencil () override { return pen; }
  brush get_leaf_background () override { return bg; }
  SI get_leaf_offset (string search) override {
    const std::string_view needle (search.data (), N(search));
    const auto text= bytes ();
    for (const auto& caret: run.carets)
      if (needle.size () <= static_cast<std::size_t> (end) - caret.byte &&
          text.substr (caret.byte, needle.size ()) == needle)
        return caret.x;
    return w ();
  }
};

struct math_glyph_box_rep final: box_rep {
  string source;
  font nominal;
  pencil pen;
  athena::text::shaped_text run;

  math_glyph_box_rep (path ip, string s, font fn, pencil p,
                      athena::text::shaped_text shaped):
    box_rep (ip), source (s), nominal (fn), pen (p), run (std::move (shaped)) {
    x1= min (0, run.advance_x); x2= max (0, run.advance_x);
    y1= run.has_ink ? run.ink_y1 : 0;
    y2= run.has_ink ? run.ink_y2 : 0;
    x3= run.has_ink ? run.ink_x1 : x1;
    x4= run.has_ink ? run.ink_x2 : x2;
    y3= y1; y4= y2;
  }
  operator tree () override { return source; }
  void display (renderer ren) override {
    ren->set_pencil (pen);
    run.draw_fixed (ren,
      std::string_view (source.data (), static_cast<std::size_t> (N(source))), 0, 0);
  }
  void draw_link_ink (renderer ren, pencil ink) override {
    ren->set_pencil (ink);
    run.draw_fixed (ren,
      std::string_view (source.data (), static_cast<std::size_t> (N(source))), 0, 0);
  }
  double left_slope () override { return nominal->slope; }
  double right_slope () override { return nominal->slope; }
  SI left_correction () override { return max (0, x1 - x3); }
  SI right_correction () override {
    return run.math ? run.math->italic_correction : max (0, x4 - x2);
  }
  SI lsub_correction () override { return -left_correction (); }
  SI rsup_correction () override { return right_correction (); }
  std::optional<SI> top_accent_attachment () override {
    return run.math ? std::optional<SI> (run.math->top_accent_attachment) : std::nullopt;
  }
  std::optional<SI> math_script_kern (
    athena::text::math_kern_corner corner, SI height) override {
    if (!run.math) return std::nullopt;
    return athena::text::open_type_math_kern (*run.math, corner, height);
  }
  SI sub_lo_base (int level) override {
    if (auto m= athena::text::math_layout_metrics (nominal))
      return -m->subscript_shift_down;
    return nominal->ysub_lo_base + (level > 0 ? nominal->yshift : 0);
  }
  SI sub_hi_lim (int) override {
    if (auto m= athena::text::math_layout_metrics (nominal)) return m->subscript_top_max;
    return nominal->ysub_hi_lim;
  }
  SI sup_lo_lim (int) override {
    if (auto m= athena::text::math_layout_metrics (nominal)) return m->superscript_bottom_min;
    return nominal->ysup_lo_lim;
  }
  SI sup_lo_base (int) override {
    if (auto m= athena::text::math_layout_metrics (nominal)) return m->superscript_shift_up;
    return nominal->ysup_lo_base;
  }
  SI sup_hi_lim (int) override {
    if (auto m= athena::text::math_layout_metrics (nominal))
      return y2 + m->superscript_baseline_drop_max;
    return nominal->ysup_hi_lim;
  }
  int get_leaf_left_pos () override { return 0; }
  int get_leaf_right_pos () override { return N(source); }
  string get_leaf_string () override { return source; }
  font get_leaf_font () override { return nominal; }
  pencil get_leaf_pencil () override { return pen; }
};

box
utf8_text_box (path ip, string source, int begin, int end, font fn, pencil pen,
               const athena::text::shaping_options& options, brush bg) {
  return tm_new<utf8_text_box_rep> (ip, source, begin, end, fn, pen, options, bg);
}

/******************************************************************************
* Text boxes
******************************************************************************/

struct xkerning_rep: concrete_struct {
  SI padding;
  SI left;
  SI right;
  xkerning_rep (SI p, SI l, SI r):
    padding (p), left (l), right (r) {}
  ~xkerning_rep() override {}
};

class xkerning {
  CONCRETE_NULL(xkerning);
  xkerning (SI p, SI l, SI r):
    rep (tm_new<xkerning_rep> (p, l, r)) {};
};

CONCRETE_NULL_CODE(xkerning);

/******************************************************************************
* Text boxes
******************************************************************************/

struct text_box_rep: public box_rep {
  int       pos;
  string    str;
  font      fn;
  pencil    pen;
  xkerning  xk;
  brush     bg;

  text_box_rep (path ip, int pos, string s, font fn, pencil pen, xkerning xk,
                brush bg);
  operator tree () override { return str; }
  box adjust_kerning (int mode, double factor) override;
  box expand_glyphs (int mode, double factor) override;

  void      display (renderer ren) override;
  void      draw_link_ink (renderer ren, pencil ink) override;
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

  path      find_box_path (SI x, SI y, SI delta, bool force, bool& found) override;
  path      find_lip () override;
  path      find_rip () override;
  path      find_right_box_path () override;
  path      find_box_path (path p, bool& found) override;
  path      find_tree_path (path bp) override;
  cursor    find_cursor (path bp) override;
  selection find_selection (path lbp, path rbp) override;

  int       get_type () override;
  int       get_leaf_left_pos () override;
  int       get_leaf_right_pos () override;
  string    get_leaf_string () override;
  font      get_leaf_font () override;
  pencil    get_leaf_pencil () override;
  brush     get_leaf_background () override;
  SI        get_leaf_offset (string search) override;
};

/******************************************************************************
* Routines for text boxes
******************************************************************************/

text_box_rep::text_box_rep (path ip, int pos2, string s,
                            font fn2, pencil p2, xkerning xk2, brush bg2):
  box_rep (ip), pos (pos2), str (s), fn (fn2), pen (p2), xk (xk2), bg (bg2)
{
  metric ex;
  fn->get_extents (str, ex);
  x1= ex->x1; y1= ex->y1;
  x2= ex->x2; y2= ex->y2;
  x3= ex->x3; y3= ex->y3;
  x4= ex->x4; y4= ex->y4;
  if (!is_nil (xk)) {
    STACK_NEW_ARRAY (xpos, SI, N(str)+1);
    fn->get_xpositions (str, xpos, xk->padding);
    x1= 0;
    x2= xpos[N(str)] + xk->right + xk->left;
    x3= x3 + xk->left + xk->padding;
    x4= x4 + (xpos[N(str)] - ex->x2) + xk->left - xk->padding;
    STACK_DELETE_ARRAY (xpos);
  }
}

box
text_box_rep::adjust_kerning (int mode, double factor) {
  if (N(str) == 0) return this;
  SI pad= (SI) tm_round ((factor * fn->wfn) / 2);
  xkerning nxk (pad, 0, 0);
  if (!is_nil (xk) && (mode & PROTRUSION_MASK) == 0) {
    nxk->left = xk->left;
    nxk->right= xk->right;
  }
  if ((mode & PROTRUSION_MASK) != 0) {
    if ((mode & START_OF_LINE) != 0)
      nxk->left = -fn->get_left_protrusion  (str, mode);
    if ((mode & END_OF_LINE) != 0)
      nxk->right= -fn->get_right_protrusion (str, mode);
  }
  if ((mode & START_OF_LINE) != 0) nxk->left  -= pad;
  if ((mode & END_OF_LINE  ) != 0) nxk->right -= pad;
  auto* result= tm_new<text_box_rep> (ip, pos, str, fn, pen, nxk, bg);
  result->source_boundary= source_boundary;
  return result;
}

box
text_box_rep::expand_glyphs (int mode, double factor) {
  if (N(str) == 0) return this;
  font nfn= fn->magnify (1.0 + factor, 1.0);
  auto* result= tm_new<text_box_rep> (ip, pos, str, nfn, pen, xk, bg);
  result->source_boundary= source_boundary;
  return result;
}

void
text_box_rep::display (renderer ren) {
  if (N(str) > 0) {
    if (bg->get_type () != brush_none) {
      brush old_bg= ren->get_background ();
      ren->set_background (bg);
      ren->clear_pattern (x1, min (y1, fn->y1), x2, max (y2, fn->y2));
      ren->set_background (old_bg);
    }
    ren->set_pencil (pen);
    if (is_nil (xk)) fn->draw (ren, str, 0, 0);
    else fn->draw (ren, str, xk->left, 0, xk->padding);
  }
}

void
text_box_rep::draw_link_ink (renderer ren, pencil ink) {
  if (N(str) == 0) return;
  ren->set_pencil (ink);
  if (is_nil (xk)) fn->draw (ren, str, 0, 0);
  else fn->draw (ren, str, xk->left, 0, xk->padding);
}

double text_box_rep::left_slope () {
  return fn->get_left_slope (str); }
double text_box_rep::right_slope () {
  return fn->get_right_slope (str); }
SI text_box_rep::left_correction () {
  return fn->get_left_correction (str); }
SI text_box_rep::right_correction () {
  return fn->get_right_correction (str); }
SI text_box_rep::lsub_correction () {
  return fn->get_lsub_correction (str); }
SI text_box_rep::lsup_correction () {
  return fn->get_lsup_correction (str); }
SI text_box_rep::rsub_correction () {
  return fn->get_rsub_correction (str); }
SI text_box_rep::rsup_correction () {
  return fn->get_rsup_correction (str); }

SI
text_box_rep::sub_lo_base (int level) {
  if (level <= 0) return fn->ysub_lo_base;
  else return fn->ysub_lo_base + fn->yshift;
}

SI
text_box_rep::sub_hi_lim  (int level) {
  (void) level;
  return fn->ysub_hi_lim;
}

SI
text_box_rep::sup_lo_lim  (int level) {
  (void) level;
  return fn->ysup_lo_lim;
}

SI
text_box_rep::sup_lo_base (int level) {
  if (level >= 0) return fn->ysup_lo_base;
  else return fn->ysup_lo_base - fn->yshift;
}

SI
text_box_rep::sup_hi_lim  (int level) {
  (void) level;
  return fn->ysup_hi_lim;
}

SI
text_box_rep::wide_correction (int mode) {
  if (mode == 0) return tm_string_length (str) <= 1;
  else return fn->get_wide_correction (str, mode);
}

/******************************************************************************
* New routines concerning the cursor
******************************************************************************/

path
text_box_rep::find_box_path (SI x, SI y, SI delta, bool force, bool& found) {
  (void) y;
  (void) force;
  found= true;
  
  STACK_NEW_ARRAY (xpos, SI, N(str)+1);
  if (is_nil (xk)) fn->get_xpositions (str, xpos);
  else {
    fn->get_xpositions (str, xpos, xk->padding);
    x += (xk->padding - xk->left);
  } 

  int prev_i, prev_x=0, i=0;
  while (i<N(str)) {
    prev_i= i;
    if (str[i]=='<')
      while ((i<N(str)) && (str[i]!='>')) i++;
    i++;

    int m= (prev_x + xpos[i]) >> 1;
    if ((x<m) || ((x==m) && (delta<0))) {
      STACK_DELETE_ARRAY (xpos);
      return path (prev_i);
    }
    prev_x= xpos[i];
  }
  STACK_DELETE_ARRAY (xpos);
  return path (i);
}

path
text_box_rep::find_lip () {
  if (is_accessible (ip)) return descend (ip, pos);
  return ip;
}

path
text_box_rep::find_rip () {
  if (is_accessible (ip)) return descend (ip, pos+ N(str));
  else return ip;
}

path
text_box_rep::find_right_box_path () {
  return path (N(str));
  /*
  if (is_accessible (ip)) return path (N(str));
  else return path (1);
  */
}

path
text_box_rep::find_box_path (path p, bool& found) {
  // cout << "Find box path " << box (this) << ", " << p
  //      << "; " << reverse (ip)
  //      << ", " << reverse (find_lip ())
  //      << " -- " << reverse (find_rip ()) << "\n";
  found= (!is_nil(p)) && is_accessible (ip);
  if (found) {
    int i= last_item (p) - pos;
    if (i < 0) return path (0);
    else if (i > N(str)) return N(str);
    else return path (i);
  }
  else return path (0);
}

path
text_box_rep::find_tree_path (path bp) {
  if (is_accessible (ip)) return reverse (descend (ip, pos+ bp->item));
  else return reverse (descend_decode (ip, bp->item <= N(str) ? 0 : 1));
}

cursor
text_box_rep::find_cursor (path bp) {
  metric ex;
  cursor cu (0, 0);
  int l= min (bp->item, N(str));
  fn->get_extents (str (0, l), ex);
  cu->ox= ex->x2;
  if (!is_nil (xk) && N(str) != 0) {
    STACK_NEW_ARRAY (xpos, SI, N(str)+1);
    fn->get_xpositions (str, xpos, xk->padding);
    SI d= xk->padding - xk->left;
    cu->ox= xpos[l] - d;
    if (l == 0) cu->ox += d;
    if (l == N(str)) cu->ox += xk->right;
    STACK_DELETE_ARRAY (xpos);
  }
  if (l != 0) {
    int k= l;
    tm_char_backwards (str, k);
    fn->get_extents (str (k, l), ex);
  }
  cu->y1= min (ex->y1, 0);
  cu->y2= max (ex->y2, fn->yx);
  cu->slope= fn->get_right_slope (str);
  return cu;
}

selection
text_box_rep::find_selection (path lbp, path rbp) {
  SI x1, y1, x2, y2;
  metric ex;
  fn->get_extents (str (0, lbp->item), ex);
  x1= ex->x2;
  fn->get_extents (str (0, rbp->item), ex);
  x2= ex->x2;
  if (!is_nil (xk) && N(str) != 0) {
    STACK_NEW_ARRAY (xpos, SI, N(str)+1);
    fn->get_xpositions (str, xpos, xk->padding);
    SI d= xk->padding - xk->left;
    x1= xpos[lbp->item] - d;
    x2= xpos[rbp->item] - d;
    if (lbp->item == 0) x1 += d;
    if (rbp->item == 0) x2 += d;
    if (lbp->item == N(str)) x1 += xk->right;
    if (rbp->item == N(str)) x2 += xk->right;
    STACK_DELETE_ARRAY (xpos);
  }
  fn->get_extents (str (lbp->item, rbp->item), ex);
  y1= ex->y1;
  y2= ex->y2;
  return selection (rectangle (x1, y1, x2, y2),
		    find_tree_path (lbp), find_tree_path (rbp));
}

/******************************************************************************
* Getting information about box
******************************************************************************/

int
text_box_rep::get_type () {
  return TEXT_BOX;
}

int
text_box_rep::get_leaf_left_pos () {
  return pos;
}

int
text_box_rep::get_leaf_right_pos () {
  return pos+ N(str);
}

string
text_box_rep::get_leaf_string () {
  return str;
}

font
text_box_rep::get_leaf_font () {
  return fn;
}

pencil
text_box_rep::get_leaf_pencil () {
  return pen;
}

brush
text_box_rep::get_leaf_background () {
  return bg;
}

SI
text_box_rep::get_leaf_offset (string search) {
  int pos= search_forwards (search, 0, str);
  if (pos == -1) return w();
  metric ex;
  fn->get_extents (str (0, pos), ex);
  return ex->x2- ex->x1;
}

/******************************************************************************
* Computing right size for rubber characters
******************************************************************************/

static int
get_number (string s, int& pos) {
  int n= N(s);
  pos= n-1;
  while (pos > 0 && s[pos] != '-') pos--;
  if (pos > 0 && s[pos-1] == '-') pos--;
  return as_int (s (pos+1, n-1));
}

static string
get_delimiter (string s, font fn, SI height) {
  int ns= N(s);
  ASSERT (ns >= 2 && s[0] == '<' && s[ns-1] == '>',
	  "invalid rubber character");
  if (is_digit (s[ns-2])) {
    int pos;
    int plus= get_number (s, pos);
    if (pos > 0) {
      string s2= s (0, pos) * ">";
      string r2= get_delimiter (s2, fn, height);
      int pos2;
      int nr2= get_number (r2, pos2);
      if (pos2 > 0) {
        int nr= max (nr2 + plus, 0);
        return r2 (0, pos2) * "-" * as_string (nr) * ">";
      }
    }
  }
  height -= PIXEL;
  string radical= s (0, N(s)-1) * "-";
  string best= radical * "0>";
  SI best_h= 0;
  int n= 0;
  SI last= 0;
  int credit= 20;
  while (credit > 0) {
    metric ex;
    string test= radical * as_string (n) * ">";
    fn->get_extents (test, ex);
    SI h= ex->y2 - ex->y1;
    if (h >= (height - (n==1? PIXEL: 0))) return test;
    if (h > best_h) { best_h= h; best= test; }
    int d= h - last;
    if (last > 0 && d > 0) {
      int plus= (height - h - 1) / d;
      if (plus <= 1 || n <= 4) {
	n++;
	last= h;
      }
      else {
	int n2= n + plus;
	metric ex2;
	string test2= radical * as_string (n2) * ">";
	fn->get_extents (test2, ex2);
	SI h2= ex2->y2 - ex2->y1;
	if (h2 >= height || h2 < h) {
	  n++;
	  last= h;
	}
	else {
	  n= n2;
	  last= 0;
	}
      }
    }
    else if (last <= 0 || n < 10) {
      n++;
      last= h;
    }
    else return best;
    credit--;
  }
  return best;
}

static string
get_wide (string s, font fn, SI width) {
  ASSERT (N(s) >= 2 && s[0] == '<' && s[N(s)-1] == '>',
	  "invalid rubber character");
  string radical= s (0, N(s)-1) * "-";
  string first  = radical * "0>";
  metric ex;
  fn->get_extents (first, ex);
  if ((ex->x2- ex->x1) >= width) return first;

  string second = radical * "1>";
  metric ey;
  fn->get_extents (second, ey);
  SI w1= ex->x2- ex->x1;
  SI w2= ey->x2- ey->x1;
  if ((w2 <= w1) || (w2 > width)) return first;
  SI  d= w2- w1;
  int n= (width-w1) / (d+1);

  int credit= 20;
  while (true) {
    string test= radical * as_string (n+1) * ">";
    fn->get_extents (test, ey);
    if (ey->x2- ey->x1 > width || credit <= 0)
      return radical * as_string (n) * ">";
    n++;
    credit--;
  }
}

static string
get_wide_stix (string s, font fn, SI width) {
  ASSERT (N(s) >= 2 && s[0] == '<' && s[N(s)-1] == '>',
	  "invalid rubber character");
  string radical= s (0, N(s)-1) * "-";
  metric ex;
  int n= 0;
  while (true) {
    string test= radical * as_string (n) * ">";
    fn->get_extents (test, ex);
    if (ex->x2- ex->x1 > width || n >= 6)
      return radical * as_string (n) * ">";
    n++;
  }
}

/******************************************************************************
* Exported routines
******************************************************************************/

static bool
single_unicode_scalar (string s) {
  std::string_view bytes (s.data (), static_cast<std::size_t> (N(s)));
  try { athena::text::require_utf8 (bytes); }
  catch (...) { return false; }
  if (bytes.empty ()) return false;
  int32_t offset= 0;
  UChar32 cp;
  U8_NEXT (bytes.data (), offset, static_cast<int32_t> (bytes.size ()), cp);
  return cp >= 0 && offset == static_cast<int32_t> (bytes.size ());
}

static bool
legacy_rubber_token (string s) {
  return N(s) >= 2 && s[0] == '<' && s[N(s)-1] == '>';
}

static std::string
rubber_character_description (string s) {
  std::string_view bytes (s.data (), static_cast<std::size_t> (N(s)));
  if (!bytes.empty () && athena::text::valid_utf8 (bytes)) {
    int32_t offset= 0;
    UChar32 cp;
    U8_NEXT (bytes.data (), offset, static_cast<int32_t> (bytes.size ()), cp);
    if (cp >= 0 && offset == static_cast<int32_t> (bytes.size ())) {
      std::ostringstream out;
      out << "U+" << std::uppercase << std::hex << std::setfill ('0')
          << std::setw (cp <= 0xffff ? 4 : 6) << static_cast<std::uint32_t> (cp);
      return out.str ();
    }
  }
  std::ostringstream out;
  const std::size_t limit= std::min<std::size_t> (bytes.size (), 8);
  for (std::size_t i= 0; i<limit; ++i) {
    if (i != 0) out << ' ';
    out << "0x" << std::uppercase << std::hex << std::setfill ('0')
        << std::setw (2)
        << static_cast<unsigned int> (static_cast<unsigned char> (bytes[i]));
  }
  if (bytes.size () > limit) out << " ...";
  return out.str ();
}

static box
invalid_rubber_box (path ip, string s, font fn) {
  const std::string detail= rubber_character_description (s);
  const std::string message= "invalid rubber character: " + detail;
  typeset_warning << message.c_str () << LF;
  box text= text_box (
    ip, 0, string (message.c_str ()), fn, pencil (red));
  return highlight_box (
    ip, text, PIXEL, brush (rgb_color (255, 240, 240)),
    brush (red), brush (red));
}

box
delimiter_box (path ip, string s, font fn, pencil pen, SI bot, SI top) {
  SI h= top - bot;
  if (single_unicode_scalar (s)) {
    auto stretched= athena::text::shape_math_stretch (
      fn, std::string_view (s.data (), static_cast<std::size_t> (N(s))), h);
    if (stretched) {
      box b= math_glyph_box (ip, s, fn, pen, std::move (stretched->run));
      SI x= -b->x1;
      SI y= (top + bot - b->y1 - b->y2) >> 1;
      SI var_bot= max (bot, b->y1 + y), var_top= min (top, b->y2 + y);
      return move_delimiter_box (ip, b, x, y, var_bot, var_top);
    }
    // A valid Unicode delimiter may be absent from the selected OpenType MATH
    // face while still being available through the normal font fallback chain.
    // Keep it visible at its natural size instead of treating it as a legacy
    // <rubber-token> and throwing on the token syntax assertion below.
    box b= math_text_box (ip, s, fn, pen);
    SI x= -b->x1;
    SI y= (top + bot - b->y1 - b->y2) >> 1;
    SI var_bot= max (bot, b->y1 + y), var_top= min (top, b->y2 + y);
    return move_delimiter_box (ip, b, x, y, var_bot, var_top);
  }
  if (!legacy_rubber_token (s)) return invalid_rubber_box (ip, s, fn);
  string r= get_delimiter (s, fn, h);
  box b= text_box (ip, 0, r, fn, pen);
  SI x= -b->x1;
  SI y= (top + bot - b->y1 - b->y2) >> 1;
  if (s == "<large-sqrt>") {
    SI sep= fn->sep, Y= y + ((b->y1 + b->y2) >> 1);
    if (Y > fn->yfrac) {
      SI d= min (min (Y - fn->yfrac, y + b->y2 - top), 2*sep);
      if (d > 0) y -= d;
    }
    else if (Y < fn->yfrac) {
      SI d= min (min (fn->yfrac - Y, bot - (y + b->y1)), 2*sep);
      if (d > 0) y += d;
    }
  }
  //cout << s << ", " << bot/PIXEL << " -- " << top/PIXEL
  //     << " -> " << r << "; " << x/PIXEL << ", " << y/PIXEL << "\n";
  //cout << "  extents: " << b->x1/PIXEL << ", " << b->y1/PIXEL
  //     << "; " << b->x2/PIXEL << ", " << b->y2/PIXEL << "\n";
  SI var_bot= max (bot, b->y1 + y), var_top= min (top, b->y2 + y);
  box mvb= move_delimiter_box (ip, b, x, y, var_bot, var_top);
  if (ends (r, "-0>")) return mvb;
  SI dy= ((mvb->y1 + mvb->y2)>>1) - fn->yfrac;
  return macro_delimiter_box (ip, mvb, fn, dy);
}

box
delimiter_box (path ip, string s, font fn, pencil pen,
               SI bot, SI top, SI mid, SI real_bot, SI real_top)
{
  SI h= top - bot;
  if (single_unicode_scalar (s)) {
    auto stretched= athena::text::shape_math_stretch (
      fn, std::string_view (s.data (), static_cast<std::size_t> (N(s))), h);
    if (stretched) {
      box b= math_glyph_box (ip, s, fn, pen, std::move (stretched->run));
      SI x= -b->x1;
      SI y= (top + bot - b->y1 - b->y2) >> 1;
      if (b->y2 - b->y1 < h) {
        y= (mid - b->y1 - b->y2) >> 1;
        y= min (top - b->y2, y);
        y= max (bot - b->y1, y);
      }
      return move_delimiter_box (ip, b, x, y, real_bot, real_top);
    }
    box b= math_text_box (ip, s, fn, pen);
    SI x= -b->x1;
    SI y= (top + bot - b->y1 - b->y2) >> 1;
    if (b->y2 - b->y1 < h) {
      y= (mid - b->y1 - b->y2) >> 1;
      y= min (top - b->y2, y);
      y= max (bot - b->y1, y);
    }
    return move_delimiter_box (ip, b, x, y, real_bot, real_top);
  }
  if (!legacy_rubber_token (s)) return invalid_rubber_box (ip, s, fn);
  string r= get_delimiter (s, fn, h);
  box b= text_box (ip, 0, r, fn, pen);
  SI x= -b->x1;
  SI y= (top + bot - b->y1 - b->y2) >> 1;
  if (b->y2 - b->y1 < h) {
    y= (mid - b->y1 - b->y2) >> 1;
    y= min (top - b->y2, y);
    y= max (bot - b->y1, y);
  }
  //cout << s << ", " << bot/PIXEL << " -- " << top/PIXEL
  //     << " -> " << r << "; " << x/PIXEL << ", " << y/PIXEL << "\n";
  //cout << "  extents: " << b->x1/PIXEL << ", " << b->y1/PIXEL
  //     << "; " << b->x2/PIXEL << ", " << b->y2/PIXEL << "\n";
  box mvb= move_delimiter_box (ip, b, x, y, real_bot, real_top);
  if (ends (r, "-0>")) return mvb;
  SI dy= ((mvb->y1 + mvb->y2)>>1) - fn->yfrac;
  return macro_delimiter_box (ip, mvb, fn, dy);
}

box
big_operator_box (path ip, string s, font fn, pencil pen, int n) {
  if (single_unicode_scalar (s)) {
    SI target= 0;
    if (n >= 2)
      if (auto metrics= athena::text::math_layout_metrics (fn))
        target= metrics->display_operator_min_height;
    auto stretched= athena::text::shape_math_stretch (
      fn, std::string_view (s.data (), static_cast<std::size_t> (N(s))), target);
    if (stretched) {
      box b= math_glyph_box (ip, s, fn, pen, std::move (stretched->run));
      if (target > 0 && stretched->extent > 0 && stretched->extent < target) {
        const double sy= static_cast<double> (target) / stretched->extent;
        b= transformed_box (ip, b, scaling (point (1.0, sy), point (0.0, 0.0)));
      }
      const SI axis= athena::text::math_layout_metrics (fn) ?
        athena::text::math_layout_metrics (fn)->axis_height : fn->yfrac;
      SI y= axis - ((b->y1 + b->y2) >> 1);
      box mvb= move_box (ip, b, 0, y, false, true);
      return macro_box (ip, mvb, fn, BIG_OP_BOX);
    }
    box b= math_text_box (ip, s, fn, pen);
    const SI axis= athena::text::math_layout_metrics (fn) ?
      athena::text::math_layout_metrics (fn)->axis_height : fn->yfrac;
    SI y= axis - ((b->y1 + b->y2) >> 1);
    return macro_box (
      ip, move_box (ip, b, 0, y, false, true), fn, BIG_OP_BOX);
  }
  if (!legacy_rubber_token (s)) return invalid_rubber_box (ip, s, fn);
  string r= s (0, N(s)-1) * "-" * as_string (n) * ">";
  metric ex;
  fn->get_extents (r, ex);
  SI y= fn->yfrac - ((ex->y1 + ex->y2) >> 1);
  box mvb= move_box (ip, text_box (ip, 0, r, fn, pen), 0, y, false, true);
  return macro_box (ip, mvb, fn, BIG_OP_BOX);
}

box
wide_box (path ip, string s, font fn, pencil pen, SI width) {
  if (single_unicode_scalar (s)) {
    auto stretched= athena::text::shape_math_stretch (
      fn, std::string_view (s.data (), static_cast<std::size_t> (N(s))), width, false);
    if (stretched && stretched->extent >= width)
      return macro_box (ip,
        math_glyph_box (ip, s, fn, pen, std::move (stretched->run)), fn);
    box base= math_text_box (ip, s, fn, pen);
    if (base->w () > 0 && base->w () < width) {
      const double sx= static_cast<double> (width) / base->w ();
      base= transformed_box (ip, base, scaling (point (sx, 1.0), point (0.0, 0.0)));
    }
    return macro_box (ip, base, fn);
  }
  if (!legacy_rubber_token (s)) return invalid_rubber_box (ip, s, fn);
  string r= get_wide (s, fn, width);
  metric ex;
  fn->get_extents (r, ex);
  box b= text_box (ip, 0, r, fn, pen);
  return macro_box (ip, b, fn);
}

box
wide_stix_box (path ip, string s, font fn, pencil pen, SI width) {
  if (single_unicode_scalar (s)) return wide_box (ip, s, fn, pen, width);
  if (!legacy_rubber_token (s)) return invalid_rubber_box (ip, s, fn);
  string r= get_wide_stix (s, fn, width);
  metric ex;
  fn->get_extents (r, ex);
  box b= text_box (ip, 0, r, fn, pen);
  return macro_box (ip, b, fn);
}

box
text_box (path ip, int pos, string s, font fn, pencil pen) {
  return tm_new<text_box_rep> (ip, pos, s, fn, pen, xkerning (),
                               brush (false));
}

box
text_box (path ip, int pos, string s, font fn, pencil pen, brush bg) {
  return tm_new<text_box_rep> (ip, pos, s, fn, pen, xkerning (), bg);
}

box
math_text_box (path ip, string source, font nominal, pencil pen) {
  auto paragraph= std::make_shared<athena::text::font_paragraph> (
    std::string (source.data (), N(source)),
    athena::text::math_font_request (nominal, athena::text::math_alphabet::normal));
  athena::text::shaping_options options;
  options.ligatures= false;
  return utf8_line_box (ip, std::move (paragraph), 0, N(source), nominal, pen, options);
}

box
math_glyph_box (path ip, string source, font nominal, pencil pen,
                athena::text::shaped_text run) {
  return tm_new<math_glyph_box_rep> (
    ip, source, nominal, pen, std::move (run));
}

box
virtual_recipe_box (path ip, string virtual_font_name, string definition,
                    font base, pencil pen) {
  int hdpi= (72 * base->wpt + (PIXEL/2)) / PIXEL;
  int vdpi= (72 * base->hpt + (PIXEL/2)) / PIXEL;
  // This is an explicit recipe, not a fallback font. A smart font reports
  // supports() for every token, including recipe names absent from all faces.
  font vfn= virtual_font (base, virtual_font_name, base->size, hdpi, vdpi,
                         true, true);
  string token= N(definition) == 1 ? definition : "<" * definition * ">";
  return text_box (ip, 0, token, vfn, pen);
}
