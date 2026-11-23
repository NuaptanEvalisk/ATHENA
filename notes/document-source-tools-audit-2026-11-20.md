# Document source and resource commands

Audit date: 2026-11-20. Updated 2026-11-23 after removing legacy file inclusion.
The other features described below remain implemented.

## Menu ownership

`src/UI/Qt/Commands/QTMDocumentMenuCommands.cpp` builds the Document menu.
`src/Editor/Commands/native_editor_actions.cpp` dispatches its editing operations
to the owning BufferActor. These commands are native C++; none runs Scheme.

## Macros

The submenu contains three commands:

| Command | Actual implementation | Effect |
| --- | --- | --- |
| Edit preamble | `document_toggle_preamble_mode()` | Shows or hides the document's preamble; creates one when absent. This duplicates the top-level Create/Show preamble entry. |
| Extract style file | `source_extract_style(true)` | Opens a new source buffer containing the current style dependencies, initial environment assignments and preamble definitions. Includes the document's main style. |
| Extract style package | `source_extract_style(false)` | Same extraction, but omits the main style dependency so the result is an add-on package. |

Extraction does not save or install an `.ats` automatically. It produces an
editable buffer using the `source` style. It excludes view-specific parameters
(`zoom-factor`, `sfactor`, `preamble`, screen width and height). It does not
extract or rewrite native C++ implementations. The intermediate XML-v2 encoding
in `source_commands.cpp` transports style source, not a downgrade of a vault
document.

Relevant implementation: `src/Editor/Commands/source_commands.cpp`,
`source_extract_style()`.

## Refresh resources

| Entry | Actual implementation | Scope |
| --- | --- | --- |
| Pictures | `tools_picture_gc()` | Resets the picture cache and requests typesetting updates for all views. Does not remove image files. |

The menu sounds document-local, but picture refresh invalidates shared resources.
It remains useful when external resources have changed without automatic detection;
it is not the same as realtime vault maintenance or rebuilding indexes.

Legacy `include` / `include*`, its insertion commands, source shortcut,
backslash `input` command, global inclusion cache and Inclusions refresh entry
have been removed without a compatibility path. HTML expansion, PDF attachment
collection and vault asset handling no longer recognize the old inclusion node.

Vault transclusion is independent and remains supported. It resolves UUIDs,
decodes source documents and extracts anchored ranges through
`src/Domains/References/transclusion_cache.cpp`, with its own caches. It never
used the retired `load_inclusion()` cache. This removal does not affect style
package loading either.

`Refresh referenced materials` is a separate command. It updates Material
citations and the referenced-materials list in the current document using its
CSL configuration. It changes the document body and requires an active vault;
it is not a cache refresh.

## Edit preamble

The preamble is a document-local block of macro definitions and assignments.
It is not an operating-system environment or a Scheme program. The top-level
entry changes label between Create preamble, Show preamble and Show main
document according to state. The Macros > Edit preamble entry calls exactly the
same toggle.

`document_commands.cpp` implements the show/hide transformation with
`show-preamble` / `hide-preamble` wrappers, moves the caret into the relevant
block, and invalidates typesetting. Existing metadata is preserved when the
document wrapper is reconstructed.

## Edit source tree

`document_toggle_source_mode()` toggles the `preamble` rendering environment
flag for the whole document. On entry it initializes `src-style`, `src-special`,
`src-compact` and `src-close` from Preferences.

This exposes the native structured tree as editable source markup. It is not a
plain XML editor, does not edit the on-disk XML file in place, and is not the
same operation as showing only the preamble. Changes still go through normal
editor operations and document validation.

## Design observations

- Macros currently serves as a small style-authoring submenu, not a macro
  manager. Its preamble entry is redundant with the top-level entry.
- Source-tree editing and `.ats` extraction still have real uses in a native
  application: eliminating Scheme does not eliminate document/style macros.
- Resource refresh should be described as shared-cache invalidation, whereas
  referenced-materials refresh is a document edit. Combining them without this
  distinction would obscure their very different effects.
