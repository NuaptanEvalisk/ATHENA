/******************************************************************************
* MODULE     : vault.hpp
* DESCRIPTION: Vault management for Math Knowledge Workbench
* COPYRIGHT  : (C) 2026  Felix
*******************************************************************************
* This software falls under the GNU general public license version 3 or later.
* It comes WITHOUT ANY WARRANTY WHATSOEVER. For details, see the file LICENSE
* in the root directory or <http://www.gnu.org/licenses/gpl-3.0.html>.
******************************************************************************/

#ifndef VAULT_HPP
#define VAULT_HPP

#include "tree.hpp"
#include "url.hpp"
#include "array.hpp"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>

class MaterialsStore;
namespace athena::filesystem { class vault_directory_lease; }

// Native, immutable operation context. Incarnations differ even when the same
// vault is closed and reopened. No GUI objects or thread-affine strings escape.
struct vault_context {
  std::filesystem::path root;
  std::filesystem::path map_db;
  std::filesystem::path namespace_db;
  std::string name;
  int node_model_version= 0;
  std::string incarnation;
  std::shared_ptr<athena::filesystem::vault_directory_lease> directory_lease;
};
using vault_context_handle= std::shared_ptr<const vault_context>;

vault_context_handle vault_capture_context ();
bool vault_context_is_current (const vault_context_handle& context);

/* Vault metadata */
struct vault_info {
  string name;
  url    root;
  url    db_url;
  url    ns_db_url;
  int    node_model_version= 0;
};

/* Global vault state */
extern bool       is_vault_active;
extern vault_info current_vault;

/* Vault lifecycle */
bool vault_active ();
vault_info vault_get_snapshot ();
string vault_get_name ();
url  vault_get_root ();
url  vault_get_map_db ();
url  vault_get_namespace_db ();
int  vault_get_node_model_version ();
MaterialsStore* vault_get_materials_store ();
string vault_load (url root_dir, string name, string db_rel_path);
string vault_load (url root_dir, string name, string db_rel_path,
                   string ns_db_rel_path);
void vault_close ();

/* CRUD for Wikilink/Transclusion Map */
void    vault_set_node (string uuid, string path, string anchor_begin, string anchor_end);
tree    vault_get_node (string uuid); // Returns a tuple (path, begin, end) or UNINIT
void    vault_remove_node (string uuid);
bool    vault_has_node (string uuid);
string  vault_find_uuid (string path, string anchor_begin, string anchor_end);
size_t  vault_rewrite_anchor_references (string path, string renames);
string  vault_generate_uuid ();

/* Vault scanning */
// Navigation can include styles without feeding them to document indexers.
enum class vault_file_scope { documents, link_targets, quick_switcher, namespace_members };
array<url> vault_get_all_files (vault_file_scope scope= vault_file_scope::documents);
array<string>    vault_get_anchors (url u);
int        vault_get_mtime (url u);

/* Recent vault persistence */
array<string> vault_get_recent ();
void vault_add_recent (url root);
void vault_clear_recent ();

#endif // VAULT_HPP
