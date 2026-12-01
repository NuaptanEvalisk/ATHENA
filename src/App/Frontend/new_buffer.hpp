
/******************************************************************************
* MODULE     : new_buffer.hpp
* DESCRIPTION: File related information for buffers
* COPYRIGHT  : (C) 1999-2012  Joris van der Hoeven
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef NEW_BUFFER_H
#define NEW_BUFFER_H
#include "tree.hpp"
#include "hashmap.hpp"
#include "url.hpp"
#include "tm_timer.hpp"
#include <memory>
#include <functional>

namespace athena::document { enum class xml_format_version; }
namespace athena::contracts { class detached_environment; }

/******************************************************************************
* The buffer class
******************************************************************************/

class new_buffer;
class new_buffer_rep: public concrete_struct {
public:
  url name;               // full name
  url master;             // base name for linking and navigation
  string fm;              // buffer format
  string title;           // buffer title (for menus)
  bool read_only;         // buffer is read only?
  bool secure;            // is the buffer secure?
  int last_save;          // last time that the buffer was saved
  time_t last_visit;      // time that the buffer was visited last
  bool menu_modified;     // GUI's last published unsaved indicator, not save state
  // UI-owner mirrors for native realtime persistence. The actor owns the
  // authoritative pause state; these fields only drive scheduling/chrome.
  bool realtime_save_paused;
  bool realtime_save_queued;
  std::uint64_t history_generation;
  std::uint64_t history_checkpoint_generation;
  bool history_snapshot_queued;

  inline new_buffer_rep (url name2):
    name (name2), master (name2),
    fm ("texmacs"), title (as_string (tail (name))),
    read_only (false), secure (is_secure (name2)),
    last_save (- (int) (((unsigned int) (-1)) >> 1)),
    last_visit (texmacs_time ()), menu_modified (false),
    realtime_save_paused (false), realtime_save_queued (false),
    history_generation (0), history_checkpoint_generation (0),
    history_snapshot_queued (false) {}
};

class new_buffer;
class new_buffer {
CONCRETE(new_buffer);
  inline new_buffer (url name): rep (tm_new<new_buffer_rep> (name)) {}
};
//CONCRETE_CODE(new_buffer);

inline new_buffer::new_buffer (const new_buffer& x):
  rep(x.rep) { INC_COUNT (this->rep); }
inline new_buffer::~new_buffer () { DEC_COUNT (this->rep); }
inline new_buffer_rep* new_buffer::operator -> () {
  return rep; }
inline new_buffer& new_buffer::operator = (const new_buffer& x) {
  if (this->rep != x.rep) {
    INC_COUNT (x.rep); DEC_COUNT (this->rep);
    this->rep=x.rep;
  }
  return *this; }

/******************************************************************************
* Low level types and routines
******************************************************************************/

class tm_buffer_rep;
typedef tm_buffer_rep* tm_buffer;
tm_buffer concrete_buffer (url name);
tm_buffer concrete_buffer_insist (url name);

/******************************************************************************
* High level routines
******************************************************************************/

array<url> get_all_buffers ();
url  make_new_buffer ();
url  make_new_source_buffer ();
// False on success, matching buffer_load/buffer_import error polarity.
bool buffer_create_source (url name);
// Create an in-memory document with an explicit version before any view exists.
// True on success; an existing buffer is left untouched and returns false.
bool initialize_buffer_tree (url name, tree doc,
                             athena::document::xml_format_version version,
                             std::shared_ptr<const athena::contracts::detached_environment> field_environment= {});
// Replace an existing in-memory baseline, preserving the caller's source format.
// True on success; invalid input is rejected before the actor sees a replacement.
bool replace_buffer_tree (url name, tree doc,
                          athena::document::xml_format_version version);
void remove_buffer (url name);
int  number_buffers ();
url  get_current_buffer ();
url  get_current_buffer_safe ();
url  path_to_buffer (path p);
void rename_buffer (url name, url new_name);
void rename_buffer_from_actor (tm_buffer buf, url new_name);
url get_master_buffer (url name);
void set_master_buffer (url name, url master);
void set_title_buffer (url name, string title);
void set_proposed_title_buffer (url name, string title);
string get_title_buffer (url name);
void set_buffer_tree (url name, tree doc);
tree get_buffer_tree (url name);
void set_buffer_body (url name, tree body);
tree get_buffer_body (url name);
url new_buffer_in_new_window (url name, tree t, tree geom= "");
int  get_last_save_buffer (url name);
void set_last_save_buffer (url name, int t);
bool is_aux_buffer (url name);
double last_visited (url name);
void visit_buffer (tm_buffer buf);
void publish_buffer_source_view (tm_buffer buf);
bool buffer_modified (url name);
bool buffer_menu_modified (url name);
void publish_buffer_menu_modified (tm_buffer buf, bool modified);
void publish_buffer_realtime_save_paused (tm_buffer buf, bool paused);
bool buffer_modified_since_autosave (url name);
void pretend_buffer_modified (url name);
void pretend_buffer_saved (url name);
void pretend_buffer_autosaved (url name);
bool buffer_has_name (url name);
bool buffer_import (url name, url src, string fm);
bool buffer_load (url name);
void buffer_open_local_document (url name, std::function<void(bool)> completed);
bool buffer_export (url name, url dest, string fm);
bool buffer_save (url name);
bool save_autosave_string (url dest, string contents);
tree import_loaded_tree (string s, url u, string fm);
tree import_tree (url u, string fm, std::string* storage_sha256= nullptr);
bool export_tree (tree doc, url u, string fm);
bool export_tree (tree doc, url u, string fm, url source);
tree load_style_tree (string package);

#endif // NEW_BUFFER_H
