
/******************************************************************************
* MODULE     : lazy_typeset.cpp
* DESCRIPTION: Lazy typesetting of various primitives
* COPYRIGHT  : (C) 1999  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#include "Typesetting/Line/lazy_typeset.hpp"
#include "boot.hpp"
#include "Typesetting/Env/local_environment.hpp"
#include "Typesetting/Line/lazy_vstream.hpp"
#include "Typesetting/Format/format.hpp"
#include "Typesetting/Stack/stacker.hpp"
#include "Typesetting/Boxes/construct.hpp"
#include "analyze.hpp"
#include "Typesetting/enunciation_surround.hpp"
#include "Typesetting/program_presentation.hpp"
#include "packrat.hpp"
#include "Typesetting/radioactive_link_scope.hpp"
#include "tree_label.hpp"
#include "node_metadata.hpp"
#include "Document/Model/slide_outline.hpp"
#include "Domains/References/node_reference_export.hpp"

array<line_item> typeset_marker (edit_env env, path ip);
array<line_item> typeset_concat (edit_env, tree t, path ip);
array<line_item> join (array<line_item> a, array<line_item> b);
lazy make_lazy_paragraph (edit_env env, tree t, path ip);
lazy make_lazy_table (edit_env env, tree t, path ip);
lazy make_lazy_canvas (edit_env env, tree t, path ip);
lazy make_lazy_ornament (edit_env env, tree t, path ip);
lazy make_lazy_art_box (edit_env env, tree t, path ip);

static string
athena_labels_mode (edit_env env) {
  if (env->get_string (PAGE_PRINTED) == "true") return "hidden";
  return get_preference ("vault labels mode", "visible");
}

/******************************************************************************
* Documents
******************************************************************************/

static bool
is_pure_white (tree t) {
  if (is_atomic (t)) {
    if (is_string (t)) {
      string s = t->label;
      for (int i=0; i<N(s); i++)
        if (s[i] != ' ' && s[i] != '\t' && s[i] != '\n' && s[i] != '\r') return false;
      return true;
    }
    return false;
  }
  if (is_func (t, PARA) || is_func (t, CONCAT) || is_func (t, WITH) || 
      is_func (t, ATTR) || is_func (t, COMPOUND) || is_func (t, SURROUND)) {
    for (int i=0; i<N(t); i++)
      if (!is_pure_white (t[i])) return false;
    return true;
  }
  return false;
}

static bool
has_label (tree t) {
  if (is_func (t, LABEL)) return true;
  if (is_atomic (t)) return false;
  for (int i=0; i<N(t); i++)
    if (has_label (t[i])) return true;
  return false;
}

static bool
is_only_labels_and_white (tree t) {
  if (is_func (t, LABEL)) return true;
  if (is_pure_white (t)) return true;
  if (is_func (t, PARA) || is_func (t, CONCAT) || is_func (t, WITH) || 
      is_func (t, ATTR) || is_func (t, COMPOUND) || is_func (t, SURROUND)) {
    for (int i=0; i<N(t); i++)
      if (!is_only_labels_and_white (t[i])) return false;
    return true;
  }
  return false;
}

lazy_document_rep::lazy_document_rep (edit_env env, tree t, path ip):
  lazy_rep (LAZY_DOCUMENT, ip)
{
  slide= is_func (t, SLIDE_PAGE) &&
         env->get_string (PAGE_MEDIUM) == "slideshow";
  if (slide)
    if (const auto* meta= athena::node::get (t)) {
      auto it= meta->properties.find ("background");
      if (it != meta->properties.end ())
        if (auto color= std::get_if<std::string> (&it->second.data))
          slide_background= string (color->data (), color->size ());
    }
  int i, n= N(t);
  string mode = athena_labels_mode (env);
  bool printed= env->get_string (PAGE_PRINTED) == "true";
  
  // cout << "lazy_document_rep: evaluating document with " << n << " children. Mode=" << mode << "\n";
  
  array<lazy> p_arr;
  const bool deck= env->get_string (PAGE_MEDIUM) == "slideshow";
  for (i=0; i<n; i++) {
    if (deck && athena::slides::division_level (t[i])) {
      if (printed) continue;
      division_ends.push_back (N(p_arr));
    }
    bool white = is_pure_white (t[i]);
    bool has = has_label (t[i]);
    bool only = is_only_labels_and_white (t[i]);
    
    // cout << "  Child " << i << ": " << t[i] << "\n";
    // cout << "    white=" << white << " has_label=" << has << " only_labels=" << only << "\n";

    if (mode == "hidden" && only && has && !printed) {
      // cout << "    -> SKIPPING\n";
      continue;
    }
    p_arr << make_lazy (env, t[i], descend (ip, i));
  }
  par = p_arr;
}

format
lazy_document_rep::query (lazy_type request, format fm) {
  if ((request == LAZY_BOX) && (fm->type == QUERY_VSTREAM_WIDTH)) {
    query_vstream_width qvw= (query_vstream_width) fm;
    array<line_item> before= qvw->before;
    array<line_item> after = qvw->after;

    SI w= 1;
    int i, n= N(par);
    for (i=0; i<n; i++) {
      format tmp_fm= make_query_vstream_width (
        i==0  ? before: array<line_item> (),
	i==n-1? after : array<line_item> ());
      format ret_fm= par[i]->query (request, tmp_fm);
      format_width fmw= (format_width) ret_fm;
      w= max (w, fmw->width);
    }
    return make_format_width (w);
  }
  return lazy_rep::query (request, fm);
}

lazy
lazy_document_rep::produce (lazy_type request, format fm) {
  if (request == type) return this;
  if (request == LAZY_VSTREAM) {
    int i, n= N(par);
    SI width= 1;
    array<line_item> before;
    array<line_item> after;
    if (fm->type == FORMAT_VSTREAM) {
      format_vstream fs= (format_vstream) fm;
      width = fs->width ;
      before= fs->before;
      after = fs->after ;
    }
    array<page_item> l;
    stack_border     sb;
    auto division= division_ends.begin ();
    for (i=0; i<n; i++) {
      format tmp_fm= make_format_vstream (width,
        i==0  ? before: array<line_item> (),
	i==n-1? after : array<line_item> ());
      if (i > 0) par[i]->propagate ();
      lazy tmp= par[i]->produce (request, tmp_fm);
      lazy_vstream tmp_vs= (lazy_vstream) tmp;
      if (i == 0) {
	l = tmp_vs->l ;
	sb= tmp_vs->sb;
      }
      else merge_stack (l, sb, tmp_vs->l, tmp_vs->sb);
      if (division != division_ends.end () && *division == i) {
        l << page_item (tuple ("slide-division-end"), 1);
        ++division;
      }
    }
    if (slide) {
      array<page_item> bounded;
      bounded << page_item (tuple ("slide-start"), 1);
      if (slide_background != "")
        bounded << page_item (tuple ("env_page", PAGE_THIS_BG_COLOR,
                                     slide_background), 1);
      bounded << l;
      bounded << page_item (tuple ("slide-end"), 1);
      l= bounded;
    }
    return lazy_vstream (ip, "", l, sb);
  }
  return lazy_rep::produce (request, fm);
}

void
lazy_document_rep::propagate () {
  if (N(par) > 0) par[0]->propagate ();
}

/******************************************************************************
* Surround
******************************************************************************/

lazy_surround_rep::lazy_surround_rep (edit_env env, tree t, path ip):
  lazy_rep (LAZY_SURROUND, ip)
{
  if (N(t) < 3) {
    par= make_lazy (env, t[N(t)-1], descend (ip, N(t)-1));
    return;
  }
  a  = typeset_concat (env, t[0], descend (ip, 0));
  b  = typeset_concat (env, t[1], descend (ip, 1));
  par= make_lazy (env, t[2], descend (ip, 2));
}

lazy_surround_rep::lazy_surround_rep
  (array<line_item> a2, array<line_item> b2, lazy par2, path ip):
    lazy_rep (LAZY_SURROUND, ip), a (a2), b (b2), par (par2) {}

format
lazy_surround_rep::query (lazy_type request, format fm) {
  if ((request == LAZY_BOX) && (fm->type == QUERY_VSTREAM_WIDTH)) {
    query_vstream_width qvw= (query_vstream_width) fm;
    array<line_item> before= qvw->before;
    array<line_item> after = qvw->after;
    if (N(a) != 0) before= join (before, a);
    if (N(b) != 0) after = join (b, after);
    format tmp_fm= make_query_vstream_width (before, after);
    return par->query (request, tmp_fm);
  }
  return lazy_rep::query (request, fm);
}

lazy
lazy_surround_rep::produce (lazy_type request, format fm) {
  if (request == type) return this;
  if (request == LAZY_VSTREAM) {
    SI               width = 1;
    array<line_item> before= a;
    array<line_item> after = b;
    if (fm->type == FORMAT_VSTREAM) {
      format_vstream fs= (format_vstream) fm;
      width = fs->width;
      before= join (fs->before, before);
      after = join (after, fs->after);
    }
    format ret_fm= make_format_vstream (width, before, after);
    return par->produce (request, ret_fm);
  }
  /*
  else if (request == LAZY_BOX) {
    box ret= (box) lazy_rep::produce (request, fm);
    array<box> bs;
    for (int i=0; i<N(a); i++) bs << a[i]->b;
    bs << ret;
    for (int i=0; i<N(b); i++) bs << b[i]->b;
    ret= concat_box (ret->ip, bs);
    return make_lazy_box (ret);
  }
  */
  return lazy_rep::produce (request, fm);
}

void
lazy_surround_rep::propagate () {
  par->propagate ();
}

lazy
add_markers (edit_env env, lazy par, path ip) {
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Hidden
******************************************************************************/

lazy_hidden_rep::lazy_hidden_rep (edit_env env2, tree t2, path ip2):
  lazy_rep (LAZY_HIDDEN, ip2), env (env2), t (t2), ip (ip2) {}

format
lazy_hidden_rep::query (lazy_type request, format fm) {
  if ((request == LAZY_BOX) && (fm->type == QUERY_VSTREAM_WIDTH))
    return make_format_width (0);
  return lazy_rep::query (request, fm);
}

lazy
lazy_hidden_rep::produce (lazy_type request, format fm) {
  if (request == type) return this;
  if (request == LAZY_VSTREAM) {
    format_vstream fvs= (format_vstream) fm; 
    stack_border temp_sb;
    array<page_item> temp_l=
      typeset_stack (env, t, ip, fvs->width,
                     fvs->before, fvs->after, temp_sb);
    int i=0, n= N(temp_l);
    for (i=0; i<n; i++)
      if (temp_l[i]->type != PAGE_CONTROL_ITEM) {
        box b= temp_l[i]->b;
        temp_l[i]->type= PAGE_HIDDEN_ITEM;
        temp_l[i]->b   = resize_box (ip, b, b->x1, 0, b->x2, 0);
        temp_l[i]->spc = space (0, 0, 0);
      }
    return lazy_vstream (ip, "", temp_l, temp_sb);
  }
  return lazy_rep::produce (request, fm);
}

void
lazy_hidden_rep::propagate () {}

/******************************************************************************
* Formatting
******************************************************************************/

lazy
make_lazy_formatting (edit_env env, tree t, path ip, string v) {
  int last= N(t)-1;
  tree new_format= env->read (v) * t (0, last);
  tree old_format= env->local_begin (v, new_format);
  array<line_item> a;
  array<line_item> b;
  if (v != CELL_FORMAT) {
    a << typeset_marker (env, descend (ip, 0));
    if (is_func (t, DATOMS)) {
      box ab= empty_box (decorate (ip), 0, 0, 0, env->fn->yx);
      box bb= empty_box (decorate (ip), 0, 0, 0, env->fn->yx);
      a << line_item (CONTROL_ITEM, OP_SKIP, ab, HYPH_INVALID, t (0, N(t)-1));
      b << line_item (CONTROL_ITEM, OP_SKIP, bb, HYPH_INVALID, tree (L(t)));
    }
    b << typeset_marker (env, descend (ip, 1));
  }
  lazy par= make_lazy (env, t[last], descend (ip, last));
  env->local_end (v, old_format);
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* With
******************************************************************************/

lazy
make_lazy_with (edit_env env, tree t, path ip) {
  const int last= N(t)-1;
  local_environment_bindings bindings;
  if (!evaluate_local_environment (*env.operator-> (), t, bindings))
    return make_lazy (env, tree (_ERROR, "bad with"), ip);
  local_environment_scope scope (*env.operator-> (), bindings);
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  lazy par= make_lazy (env, t[last], descend (ip, last));
  scope.finish ();
  return lazy_surround (a, b, par, ip);
}

lazy
make_lazy_with_package (edit_env env, tree t, path ip) {
  if (N(t) != 2) return make_lazy (env, tree (_ERROR, "bad with-package"), ip);
  scoped_package_environment scope (*env.operator-> (), t[0]);
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  lazy par= make_lazy (env, t[1], descend (ip, 1));
  scope.finish ();
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Compound
******************************************************************************/

lazy
make_lazy_compound (edit_env env, tree t, path ip) {
  if (athena_is_enunciation_background (t))
    return make_lazy (
      env, attach_right (
        athena_enunciation_background_render_rewrite (t), ip));
  if (athena_is_enunciation_surround (t))
    return make_lazy (
      env, attach_right (
        athena_enunciation_surround_render_rewrite (env, t), ip));
  if (athena_is_proof_qed_layout (t))
    return make_lazy (
      env, attach_right (athena_proof_qed_layout_rewrite (env, t), ip));

  int d;
  tree f;
  string macro_name;
  if (athena::program::is_program (t)) {
    d= 0;
    macro_name= "program";
    f= native_program_macro (t);
  }
  else if (!athena::slides::kind (t).empty ()) {
    d= 0;
    macro_name= "slide-page";
    f= native_slide_macro (env.operator-> (), t);
  }
  else if (athena::enunciation::is_enunciation (t)) {
    d= 0;
    macro_name= "enunciation";
    f= native_enunciation_macro (env.operator-> (), t);
  }
  else if (L(t) == COMPOUND) {
    d= 1;
    f= t[0];
    if (is_compound (f)) f= env->exec (f);
    if (is_atomic (f)) {
      macro_name= f->label;
      if (env->provides (macro_name)) f= env->read (macro_name);
      else f= tree (_ERROR, "compound " * macro_name);
    }
  }
  else {
    macro_name= as_string (L(t));
    if (env->provides (macro_name)) f= env->read (macro_name);
    else f= tree (_ERROR, "compound " * macro_name);
    d= 0;
  }

  array<line_item> a;
  array<line_item> b;
  if (/*NON_CHILD_ENFORCING(t)&&*/ (!is_decoration (ip))) {
    a= typeset_marker (env, descend (ip, 0));
    b= typeset_marker (env, descend (ip, 1));
  }
  lazy par;

  if (is_applicable (f)) {
    int i, n=N(f)-1, m=N(t)-d;
    
    // WYVERN EDITION: Inject background colors for enunciations
    string var= macro_name;
    
    string color_kind= athena_enunciation_color_kind (var, t);
    if (color_kind != "") {
      string col = get_preference ("vault " * color_kind * " color", "none");
      if (col != "none") {
        f = copy(f); // Must copy before modifying the global macro definition
        f[n] = tree(WITH, "vault-enunciation-color", col, f[n]);
      }
    }
    else if (var == "render-enunciation" || var == "render-proof") {
      if (env->provides("vault-enunciation-color")) {
        string col = as_string(env->read("vault-enunciation-color"));
        if (col != "none") {
          f = copy(f); // Must copy before modifying
          tree body= copy (f[n]);
          bool found= false;
          if (var == "render-enunciation")
            body= athena_set_enunciation_surround_color (
              body, tree (col), found);
          if (found) f[n]= body;
          else {
            if (var == "render-proof")
              body= tree(WITH, "vault-enunciation-color", "none", body);
            tree bg= tree (COMPOUND,
                           tree ("athena-enunciation-background"),
                           tree (col), body);
            f[n] = tree(COMPOUND, tree("padded*"), bg);
          }
        }
      }
    }

    env->macro_arg= list<hashmap<string,tree> > (
      hashmap<string,tree> (UNINIT), env->macro_arg);
    env->macro_src= list<hashmap<string,path> > (
      hashmap<string,path> (path (DECORATION)), env->macro_src);
    if (L(f) == XMACRO) {
      if (is_atomic (f[0])) {
	string var= f[0]->label;
	env->macro_arg->item (var)= t;
	env->macro_src->item (var)= ip;
      }
    }
    else for (i=0; i<n; i++)
      if (is_atomic (f[i])) {
	string var= f[i]->label;
	env->macro_arg->item (var)=
	  i<m? t[i+d]: attach_dip (tree (UNINIT), decorate_right(ip));
	env->macro_src->item (var)= i<m? descend (ip,i+d): decorate_right(ip);
      }
    bool suppress_links= athena_suppresses_radioactive_links (macro_name);
    tree old_radioactive_scope;
    if (suppress_links)
      old_radioactive_scope=
        env->local_begin ("athena-radioactive-links-suppressed", "true");
    if (is_decoration (ip)) par= make_lazy (env, attach_here (f[n], ip));
    else par= make_lazy (env, attach_right (f[n], ip));
    if (suppress_links)
      env->local_end ("athena-radioactive-links-suppressed",
                      old_radioactive_scope);
    env->macro_arg= env->macro_arg->next;
    env->macro_src= env->macro_src->next;
  }
  else {
    if (is_decoration (ip)) par= make_lazy (env, attach_here (f, ip));
    else par= make_lazy (env, attach_right (f, ip));
  }
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Rewrite
******************************************************************************/

lazy
make_lazy_rewrite (edit_env env, tree t, path ip) {
  tree r= env->rewrite (t);
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  lazy par= make_lazy (env, attach_right (r, ip));
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Eval
******************************************************************************/

lazy
make_lazy_eval (edit_env env, tree t, path ip) {
  tree r;
  if (is_func (t, EVAL, 1))
    r= env->exec (t[0]);
  else if (is_func (t, QUASI, 1))
    r= env->exec (tree (QUASIQUOTE, t[0]));
  else r= env->exec (t);
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  lazy par= make_lazy (env, attach_right (r, ip));
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Auto
******************************************************************************/

lazy
make_lazy_auto (edit_env env, tree t, path ip, tree f) {
  array<line_item> a;
  array<line_item> b;
  if (!is_decoration (ip)) {
    a= typeset_marker (env, descend (ip, 0));
    b= typeset_marker (env, descend (ip, 1));
  }

  lazy par;
  env->macro_arg= list<hashmap<string,tree> > (
    hashmap<string,tree> (UNINIT), env->macro_arg);
  env->macro_src= list<hashmap<string,path> > (
    hashmap<string,path> (path (DECORATION)), env->macro_src);
  string var= f[0]->label;
  env->macro_arg->item (var)= t;
  env->macro_src->item (var)= ip;
  if (is_decoration (ip)) par= make_lazy (env, attach_here (f[1], ip));
  else par= make_lazy (env, attach_right (f[1], ip));
  env->macro_arg= env->macro_arg->next;
  env->macro_src= env->macro_src->next;

  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Argument
******************************************************************************/

lazy
make_lazy_argument (edit_env env, tree t, path ip) {
  string name;
  tree   value;
  path   valip= decorate_right (ip);

  tree r= t[0];
  if (is_compound (r)) value= tree (_ERROR, "bad arg");
  else {
    name = r->label;
    if ((!is_nil (env->macro_arg)) && env->macro_arg->item->contains (r->label)) {
      value= env->macro_arg->item [name];
      if (!is_func (value, BACKUP)) {
	path new_valip= env->macro_src->item [name];
	if (is_accessible (new_valip)) valip= new_valip;
      }
    }
    else value= compound ("src-unknown", name);
  }

  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  list<hashmap<string,tree> > old_var= env->macro_arg;
  list<hashmap<string,path> > old_src= env->macro_src;
  if (!is_nil (env->macro_arg)) env->macro_arg= env->macro_arg->next;
  if (!is_nil (env->macro_src)) env->macro_src= env->macro_src->next;

  if (N(t) > 1) {
    int i, n= N(t);
    for (i=1; i<n; i++) {
      tree r= env->exec (t[i]);
      if (!is_int (r)) {
        value= tree (_ERROR, "arg " * name);
        valip= decorate_right (ip);
        break;
      }
      int nr= as_int (r);
      if ((!is_compound (value)) || (nr<0) || (nr>=N(value))) {
        value= tree (_ERROR, "arg " * name);
        valip= decorate_right (ip);
        break;
      }
      value= value[nr];
      valip= descend (valip, nr);
    }
  }
  lazy par= make_lazy (env, attach_here (value, valip));

  env->macro_arg= old_var;
  env->macro_src= old_src;
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Mark and expand_as
******************************************************************************/

lazy
make_lazy_mark (edit_env env, tree t, path ip) {
  // cout << "Lazy mark: " << t << ", " << ip << "\n";
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));

  if (is_func (t[0], ARG) &&
      is_atomic (t[0][0]) &&
      (!is_nil (env->macro_arg)) &&
      env->macro_arg->item->contains (t[0][0]->label))
    {
      string name = t[0][0]->label;
      tree   value= env->macro_arg->item [name];
      path   valip= decorate_right (ip);
      if (!is_func (value, BACKUP)) {
	path new_valip= env->macro_src->item [name];
	if (is_accessible (new_valip)) valip= new_valip;
      }

      if (N(t[0]) > 1) {
	int i, n= N(t[0]);
	for (i=1; i<n; i++) {
	  tree r= env->exec (t[0][i]);
	  if (!is_int (r)) break;
	  int nr= as_int (r);
	  if ((!is_compound (value)) || (nr<0) || (nr>=N(value))) break;
	  value= value[nr];
	  valip= descend (valip, nr);
	}
      }
      if (is_func (t, VAR_MARK)) {
        if (!is_nil (valip) && valip->item >= 0) {
          a= typeset_marker (env, descend (valip->next, 0));
          b= typeset_marker (env, descend (valip->next, 1));
        }
      }
      else if (is_compound (value)) {
	a= typeset_marker (env, descend (valip, 0));
	b= typeset_marker (env, descend (valip, 1));
      }
    }

  lazy par= make_lazy (env, t[1], descend (ip, 1));
  lazy ret= lazy_surround (a, b, par, ip);
  return lazy_surround (a, b, par, ip);
}

lazy
make_lazy_expand_as (edit_env env, tree t, path ip) {
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  lazy par= make_lazy (env, t[1], descend (ip, 1));
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Locus
******************************************************************************/

struct lazy_locus_rep: public lazy_surround_rep {
  list<string> ids;
  string ref, anchor;
  SI pixel;
  bool cursor_transparent;

  lazy_locus_rep (array<line_item> a, array<line_item> b, lazy par, path ip,
                   list<string> ids2, string ref2, string anchor2, SI pixel2,
                   bool cursor_transparent2):
    lazy_surround_rep (a, b, par, ip), ids (ids2), ref (ref2),
    anchor (anchor2), pixel (pixel2),
    cursor_transparent (cursor_transparent2) {}

  lazy produce (lazy_type request, format fm) override {
    lazy result= lazy_surround_rep::produce (request, fm);
    if (request != LAZY_VSTREAM) return result;
    lazy_vstream stream= (lazy_vstream) result;
    array<page_item> lines (N(stream->l));
    for (int i=0; i<N(lines); ++i) {
      lines[i]= copy (stream->l[i]);
      if (lines[i]->type == PAGE_LINE_ITEM || lines[i]->type == PAGE_HIDDEN_ITEM)
        lines[i]->b= locus_box (lines[i]->b->ip, lines[i]->b, ids,
                               pixel, ref, anchor, cursor_transparent);
    }
    return lazy_vstream (ip, stream->channel, lines, stream->sb);
  }
};

lazy
make_lazy_locus (edit_env env, tree t, path ip) {
  extern bool build_locus (edit_env env, tree t, list<string>& ids, string& c,
                           string& ref, string& anchor,
                           bool& cursor_transparent);
  list<string> ids;
  string col, ref, anchor;
  bool cursor_transparent;
  if (!build_locus (env, t, ids, col, ref, anchor, cursor_transparent) &&
      N(ids) == 0 && ref == "" && anchor == "")
    typeset_warning << "Ignored unaccessible loci\n";
  int last= N(t)-1;
  tree old_col= env->read (COLOR);
  env->write_update (COLOR, col);
  array<line_item> a= typeset_marker (env, descend (ip, 0));
  array<line_item> b= typeset_marker (env, descend (ip, 1));
  tree old_scope= env->local_begin ("athena-inside-locus", "true");
  lazy par= make_lazy (env, t[last], descend (ip, last));
  env->local_end ("athena-inside-locus", old_scope);
  env->write_update (COLOR, old_col);
  if (!is_nil (ids) || ref != "" || anchor != "")
    return tm_new<lazy_locus_rep> (
      a, b, par, ip, ids, ref, anchor, env->pixel, cursor_transparent);
  return lazy_surround (a, b, par, ip);
}

/******************************************************************************
* Main routine
******************************************************************************/

static tree inactive_m
  (MACRO, "x",
   tree (REWRITE_INACTIVE, tree (ARG, "x", "0"), "once*"));
static tree var_inactive_m
  (MACRO, "x",
   tree (REWRITE_INACTIVE, tree (ARG, "x", "0"), "recurse*"));

static lazy
make_lazy_impl (edit_env env, tree t, path ip) {
  /*
  if (is_accessible (ip)) {
    if (obtain_ip (t) != ip)
      cout << "Wrong ip: " << t << "\n";
  }
  */

  if (!is_accessible (ip)) {
    path ip2= obtain_ip (t);
    if (ip2 != path (DETACHED))
      ip= ip2;
  }

  if (env->hl_lan != 0)
    env->lan->highlight (t);

  switch (L(t)) {
  case SLIDE_PAGE:
    if (!athena::slides::kind (t).empty ()) return make_lazy_compound (env, t, ip);
    return lazy_document (env, t, ip);
  case DOCUMENT:
    return lazy_document (env, t, ip);
  case SURROUND:
    return lazy_surround (env, t, ip);
  case HIDDEN:
    return lazy_hidden (env, t, ip);
  case DATOMS:
    return make_lazy_formatting (env, t, ip, ATOM_DECORATIONS);
  case DLINES:
    return make_lazy_formatting (env, t, ip, LINE_DECORATIONS);
  case DPAGES:
    return make_lazy_formatting (env, t, ip, PAGE_DECORATIONS);
  case TFORMAT:
    return make_lazy_formatting (env, t, ip, CELL_FORMAT);
  case TABLE:
    return make_lazy_table (env, t, ip);
  case WITH:
    return make_lazy_with (env, t, ip);
  case WITH_PACKAGE:
    return make_lazy_with_package (env, t, ip);
  case ARG:
    return make_lazy_argument (env, t, ip);
  case MAP_ARGS:
    // FIXME: we might want to merge make_lazy_rewrite and make_lazy_eval
    // 'map_args' is implemented using 'eval' for bridges,
    // but agreeing on a single choice would be better
    return make_lazy_rewrite (env, t, ip);
  case MARK:
  case VAR_MARK:
    return make_lazy_mark (env, t, ip);
  case EXPAND_AS:
    return make_lazy_expand_as (env, t, ip);
  case EVAL:
  case QUASI:
    return make_lazy_eval (env, t, ip);
  case COMPOUND:
    return make_lazy_compound (env, t, ip);
  case EXTERN:
  case DERIVED_DIRECTORY:
    return make_lazy_rewrite (env, t, ip);
  case STYLE_ONLY:
  case VAR_STYLE_ONLY:
  case ACTIVE:
  case VAR_ACTIVE:
    return make_lazy_compound (env, t, ip);
  case INACTIVE:
    return make_lazy_auto (env, t, ip, inactive_m);
  case VAR_INACTIVE:
    return make_lazy_auto (env, t, ip, var_inactive_m);
  case REWRITE_INACTIVE:
    return make_lazy_rewrite (env, t, ip);
  case LOCUS:
    return make_lazy_locus (env, t, ip);
  case HLINK:
  case ACTION:
    return make_lazy_compound (env, t, ip);
  case CANVAS:
    return make_lazy_canvas (env, t, ip);
  case ORNAMENT:
    return make_lazy_ornament (env, t, ip);
  case ART_BOX:
    return make_lazy_art_box (env, t, ip);
  default:
    if (L(t) < START_EXTENSIONS) return make_lazy_paragraph (env, t, ip);
    else return make_lazy_compound (env, t, ip);
  }
}

struct lazy_export_node_rep: public lazy_surround_rep {
  tree source;

  lazy_export_node_rep (tree source2, lazy body, path ip):
    lazy_surround_rep (array<line_item> (), array<line_item> (), body, ip),
    source (source2) {}

  lazy produce (lazy_type request, format fm) override {
    lazy result= lazy_surround_rep::produce (request, fm);
    if (request != LAZY_VSTREAM ||
        athena::node_reference::export_node_destination (source) == "")
      return result;
    lazy_vstream stream= (lazy_vstream) result;
    for (int i= 0; i < N(stream->l); ++i)
      if (stream->l[i]->type == PAGE_LINE_ITEM &&
          stream->l[i]->b->x3 < stream->l[i]->b->x4 &&
          stream->l[i]->b->y3 < stream->l[i]->b->y4) {
        array<page_item> lines (N(stream->l));
        for (int j= 0; j < N(lines); ++j) lines[j]= stream->l[j];
        lines[i]= copy (lines[i]);
        lines[i]->b= athena::node_reference::decorate_export_node (
          source, lines[i]->b);
        return lazy_vstream (ip, stream->channel, lines, stream->sb);
      }
    return result;
  }
};

lazy
make_lazy (edit_env env, tree t, path ip) {
  // A rewritten macro can retain its original attached source even when its
  // presentation is laid out at a decorative path. Record that source entry
  // without changing the decorative path used to render the lazy node.
  path source= ip;
  if (!is_accessible (source)) {
    const path attached= obtain_ip (t);
    if (is_accessible (attached)) source= attached;
  }
  source_occurrence_scope occurrence (*env.operator-> (), t, source);
  lazy result= make_lazy_impl (env, t, ip);
  occurrence.finish ();
  if (!athena::node_reference::export_node_destinations_active () ||
      athena::node_reference::export_node_destination (t) == "" ||
      result->type == LAZY_PARAGRAPH || result->type == LAZY_HIDDEN)
    return result;
  return tm_new<lazy_export_node_rep> (t, result, ip);
}

/*
lazy
make_lazy (edit_env env, tree t, path ip) {
  cout << "Make lazy " << t << LF << INDENT;
  lazy r= make_lazy_sub (env, t, ip);
  cout << UNINDENT << "Made lazy" << LF;
  return r;
}
*/
