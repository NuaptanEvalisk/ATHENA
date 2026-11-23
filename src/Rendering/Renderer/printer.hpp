
/******************************************************************************
* MODULE     : printer.hpp
* DESCRIPTION: Windows under X
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef PRINTER_H
#define PRINTER_H
#include "Rendering/Renderer/renderer.hpp"
#include "gui.hpp"
#include "hashmap.hpp"
#include "url.hpp"

class printer_rep: public renderer_rep {
  url      ps_file_name;
  int      dpi;
  int      nr_pages;
  string   page_type;
  bool     landscape;
  double   paper_w;
  double   paper_h;
  int      psw;
  int      psh;
  bool     use_alpha;
  string   prologue;
  string   body;
  int      cur_page;
  int      linelen;

  color    fg, bg;
  int      opacity;
  pencil   pen;
  brush    bgb;
  int      ncols;
  SI       lw;
  int      nwidths;
  string   cfn;
  int      nfonts;
  SI       xpos, ypos;
  bool     tex_flag;
  tree     toc;

  hashmap<string,string> defs;
  hashmap<string,string> tex_chars;
  hashmap<string,string> tex_width;
  hashmap<string,string> tex_fonts;
  hashmap<string,array<int> > tex_font_chars;
  hashmap<string,string> metadata;

public:
  printer_rep (url ps_file_name, int dpi, int nr_pages,
	       string ptype, bool landsc, double paper_w, double paper_h);
  ~printer_rep () override;
  bool is_printer () override;
  void next_page () override;

  /*********************** subroutines for printing **************************/

  void define (string comm, string defn);
  void sep ();
  void cr ();
  void print (string s);
  void print (SI x, SI y);
  void move_to (SI x, SI y);
  string define_alpha (int a);
  void select_color (color c);
  void select_line_width (SI w);

  /********************* subroutines for drawing text ************************/

  void make_tex_char (string name, N8 c, glyph gl);
  void select_tex_font (string name);
  void generate_tex_fonts ();

  /************************ subroutines hyperlinks ***************************/

  void anchor (string label, SI x1, SI y1, SI x2, SI y2) override;
  void href (string label, SI x1, SI y1, SI x2, SI y2) override;
  void toc_entry (string kind, string title, SI x, SI y) override;
  void generate_toc_item (tree t);
  void generate_toc ();
  void set_metadata (string kind, string val) override;
  void generate_metadata ();

  /********************** routines from renderer.hpp *************************/

  void set_transformation (frame fr) override;
  void reset_transformation () override;

  void   set_clipping (SI x1, SI y1, SI x2, SI y2, bool restore= false) override;
  pencil get_pencil () override;
  brush  get_background () override;
  void   set_pencil (pencil p) override;
  void   set_background (brush b) override;
  void   clear_device (SI, SI, SI, SI) override {}
  void   draw (int char_code, font_glyphs fn, SI x, SI y) override;
  void   draw_utf8 (const athena::text::shaped_text& run,
                   std::string_view source, SI x, SI y) override;
  void   line (SI x1, SI y1, SI x2, SI y2) override;
  void   lines (array<SI> x, array<SI> y) override;
  void   clear (SI x1, SI y1, SI x2, SI y2) override;
  void   fill (SI x1, SI y1, SI x2, SI y2) override;
  void   arc (SI x1, SI y1, SI x2, SI y2, int alpha, int delta) override;
  void   fill_arc (SI x1, SI y1, SI x2, SI y2, int alpha, int delta) override;
  void   polygon (array<SI> x, array<SI> y, bool convex=true) override;

  void fetch (SI x1, SI y1, SI x2, SI y2, renderer ren, SI x, SI y) override;
  void new_shadow (renderer& ren) override;
  void delete_shadow (renderer& ren) override;
  void get_shadow (renderer ren, SI x1, SI y1, SI x2, SI y2) override;
  void put_shadow (renderer ren, SI x1, SI y1, SI x2, SI y2) override;
  void apply_shadow (SI x1, SI y1, SI x2, SI y2) override;

  renderer shadow (picture& pic, SI x1, SI y1, SI x2, SI y2) override;
  void draw_picture (picture p, SI x, SI y, int alpha) override;
  void draw_scalable (scalable im, SI x, SI y, int alpha) override;
  void image (string name, string eps, SI x1, SI y1, SI x2, SI y2,
              SI w, SI h, SI x, SI y, int alpha);
};

renderer printer (url ps_file_name, int dpi, int nr_pages= 1,
		  string page_type= "a4", bool landscape= false,
		  double paper_w= 21.0, double paper_h= 29.7);

#endif // defined PRINTER_H
