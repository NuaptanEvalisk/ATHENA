# ATHENA

<p align="center">
  <img src="misc/images/icon_fullsize.png" alt="ATHENA icon" width="160">
</p>

**Advanced Typesetting and Hypertext Environment for Notes and Archives**

ATHENA is a mathematics-centered knowledge work environment built from GNU
TeXmacs. It combines high-quality structured WYSIWYG typesetting with vaults,
wikilinks, transclusions, namespaces, fast search, cloud task sync, continuous
RAG, and import tooling for large Obsidian-style mathematical note
collections.

![ATHENA screenshot](../screenshot.png)

## Warning: ATHENA Is Not For Everyone

Use ATHENA only if you are disappointed with **both LaTeX and Obsidian**.

ATHENA is not a LaTeX editor, not an Obsidian clone, and not a conservative
TeXmacs distribution. It is an experimental research notebook and mathematical
knowledge infrastructure. It assumes that you want semantic mathematical
documents, native typesetting, cross-document structure, vault-wide operations,
and deep customization more than you want broad ecosystem compatibility.

If plain Markdown is enough, use Obsidian. If batch typesetting and source-text
control are enough, use LaTeX. ATHENA exists for the uncomfortable middle:
interactive mathematical writing at scale.

## What ATHENA Is

ATHENA is a fork of GNU TeXmacs with major changes:

- The application and runtime tree are rebranded as ATHENA.
- The default document format uses `.ath`.
- The user configuration directory is `~/.ATHENA`.
- The executable is `ATHENA.bin`.
- ATHENA introduces AST nodes and runtime behavior that upstream TeXmacs does
  not understand.

ATHENA can still benefit from TeXmacs' core strengths: structured documents,
native mathematical editing, high-quality layout, TeX-style fonts, and a deep
style system. Commands and callbacks execute natively; external automation uses
AUDMAP. The project also inherits decades of work by Joris van der Hoeven and
the GNU TeXmacs contributors.

## Changes in 0.14

- Edit slides in an `.ath` document, add sections and a linked Outline, then
  export an `.atp` for the standalone Linux or Windows Player. Both players
  support section covers, animations and the phone presenter's motion laser.
- Use **File > Export > Export as PDF (with options)** for handouts, sheet
  headers and footers, plain colors or an embedded editable document.
  Each presentation step becomes a PDF page before handout layout.
- Materials can match earlier revisions of annotated PDFs. The Insert menu
  offers citations, bibliographies and file attachments. **File > Share by
  Drag and Drop** sends a document or export to another application.
- Configure the optional AUDMAP-based MCP bridge in **Preferences >
  Connectivity**. Grant commands separately for each resource type, including
  native tree, LaTeX and HTML reads.
- Open the illustrated manual from Help. The editable source format remains
  XML v3. Use transclusion instead of legacy inclusion and named placeholders
  such as `%TYPE% %NAME%` in wikilink templates.

## Changes in 0.13

Slide pages now have native thumbnails, style-defined layouts and shared
fields. Seafoam is a built-in presentation style. A separate player runs
page transitions and object animations. For long mathematical notes, the
first repaint uses the complete layout, with reusable text and math shaping
and asynchronous directory caches. Quick Switcher and link inserters show
matched letters and type badges; link previews no longer move the viewport.
Document settings combines layout, colors and metadata. The document
format remains XML v3.

## Changes in 0.12

Version 0.12 removes the embedded Scheme/Guile application runtime. Native C++
commands, XML-generated typed dispatch, JSON keymaps and actor-owned callbacks
now drive the supported editor and document workflows; the remaining
S-expression handling is for legacy *data*, not executing Scheme programs.
The native XML v3 document format introduced in 0.11 is unchanged.

This release also improves structured math insertion, caret placement and PDF
layout, adds ProofTrack links between mathematical statements and proofs,
extends native semantic heading editing, and reorganizes source code, services,
clients and tests according to their runtime ownership.

## Major Features

### Vaults

ATHENA vaults are self-contained mathematical knowledge bases.

- Load and track a current vault through `Vaultfile.json`.
- Use `.ath` as the primary ATHENA document format.
- Keep vault-scoped preferences in addition to global preferences.
- Open recent vaults and optionally auto-open vault startup pages or one-time
  startup pages.
- Edit `Vaultfile.json` metadata, map database paths, namespace database paths, local
  preference paths, startup pages, maintenance summary folders, and RAG index
  paths from Preferences.
- Browse vault contents in native Qt ADS panes.
- Use a vault quick switcher, command palette, outline pane, backup viewer, and
  error messages pane.
- Persist ADS pane layout across sessions.
- Check GitHub releases at startup, when enabled in Preferences, and show an
  ATHENA toast when a newer release is available.

### Wikilinks

ATHENA supports Obsidian-like links adapted to structured mathematical
documents.

- Link to files and anchors through stable UUID-backed mappings.
- Insert wikilinks through a Qt wizard.
- Locate targets by choosing a file first or by vault-wide search.
- Preview target context using an embedded rendered ATHENA preview.
- Filter link search by namespace and enunciation type.
- Repair and resolve links when filenames or anchors move.
- Repair broken transclusions by updating the UUID anchor map instead of
  reinserting content.
- Render card links for files, PDFs, external links, and TMFS destinations.

### Transclusions

ATHENA can embed content from another document into the current one.

- Transclude theorem-like enunciations.
- Transclude arbitrary ranges between anchors.
- Use preview-backed Qt insertion workflows.
- Jump from a transclusion back to its source.
- Detect cycles to avoid recursive rendering failures.
- Preserve source enunciation colors inside transclusion boxes.

### Namespaces

Namespaces are one of ATHENA's central knowledge-organization features. They
classify files by filename templates rather than filesystem folders.

Namespace support includes:

- Abstract, semi-concrete, and concrete namespaces.
- SQLite-backed namespace persistence inside vaults.
- Template derivation checks for parent/subspace inference.
- Explicit and derived parent relationships.
- Concrete namespace style paths and initial-content templates.
- Namespace manager ADS pane with wizard-based creation/editing.
- Namespace explorer ADS pane.
- Optional vault root namespace stored in `Vaultfile.json`, with startup validation
  and a namespace explorer mode that shows only that root at the top level.
- Optional namespace explorer simplification that folds redundant descendants
  under an ellipsis branch when a shorter containment path is already visible.
- Namespace TMFS pages: `tmfs://ns/name`.
- Technical summaries via `tmfs://ns/!name`.
- Optional namespace homepages written as `.ath` documents.
- Dynamic homepage tags such as namespace name, type, parents, children,
  filename template, sorter, matches, and technical-summary link.
- Namespace-aware quick switcher.
- Namespace-aware global search.
- Namespace-aware file creation.
- Neighborhood viewer for path-based and direct namespace-based navigation,
  with current-note alignment across neighborhoods.
- Wayland and Windows gestures for switching to neighboring notes and cycling
  the selected neighborhood.
- Sandboxed custom Luau sorters with typed capture fields and exact int64 keys.
- Offline explicit-mapping migration removes migrated legacy C sorter sources
  after the namespace database commit; there is no C sorter fallback.
- Built-in trivial sorting behavior.
- Generated sub-product namespaces with structural restricted, lexicographic,
  and constraint-union sorter compositions.
- Reverse, direct, and global hierarchy graph panes using ATHENA's native graph
  renderer and Boost force-directed layouts rather than Graphviz.
- Insertable reverse hierarchy diagrams and namespace export hierarchy
  diagrams.
- Context actions for moving between namespace explorer, namespace manager, and
  vault explorer selections.
- Namespace export to a book-style document with cover metadata, table of
  contents, selected hierarchy diagrams, optional reverse hierarchy context,
  DataArt covers, rewritten internal wikilinks, and working PDF jumps.
- A dedicated namespace manual under Help -> Manual.

### Search

ATHENA has a rendered, occurrence-level global search pane.

- Search entire vaults or restrict to a namespace.
- Restrict hits to a chosen enunciation type, or search without that
  requirement.
- Show individual occurrences rather than just filenames.
- Preview hit neighborhoods in a rendered read-only ATHENA buffer.
- Navigate by double-clicking an occurrence.
- Preserve preview width, document zoom, and ADS pane behavior.
- Pop out the search pane and resize it like other ADS panes.
- Use improved fuzzy ranking for vault and namespace search workflows.

### Editing Workflow

ATHENA adds editing modes and feedback aimed at large mathematical notes.

- Live spell checking.
- Spell-check correction suggestions in the context menu.
- Optional live heading word counts beside headings.
- Configurable live footer statistics with placeholders for document words,
  characters, lines, current heading words, and current enunciation/block
  words.
- Typewriter mode for reflow-oriented editing.
- Configurable editor focus boxes and marked-space rendering.
- Optional disabling of the UNIX primary-selection middle-click paste behavior.
- Scroll and cursor preservation across resize and automatic anchoring.
- Unsaved-buffer listing before quit.

### Mathematical Input

ATHENA heavily customizes the math typing experience.

- Mathematica-style shortcuts for common structures:
  - `Ctrl+/` fraction
  - `Ctrl+2` square root
  - `Ctrl+9` text in math
  - `Ctrl+6` superscript
  - `Ctrl+-` subscript
  - `Ctrl+7` overscript
  - `Ctrl+4` underscript
  - `Ctrl+Space` jump out
  - `Ctrl+>` and `Ctrl+.` enlarge structural selection
- Mathematica-style table editing shortcuts:
  - `Ctrl+,` insert column right
  - `Ctrl+Shift+,` insert column left
  - `Ctrl+Enter` insert row below
  - `Ctrl+Shift+Enter` insert row above
- ESC symbol picker at the cursor.
- Data-driven ESC symbol picker table loaded from
  `ATHENA/misc/input/escape-symbol-picker.json`.
- A Preferences editor for the ESC quick symbol inserter JSON, with user edits
  saved under `~/.ATHENA`.
- ESC aliases for Greek letters, blackboard symbols, operators, arrows,
  brackets, norm bars, math fonts, limits, group names, and common snippets.
- Additional backslash aliases for theorem-like environments.
- Extended textual math operators, including algebra/category/geometry names
  such as `Hom`, `Aut`, `Spec`, `coker`, `rank`, `trdeg`, and `rel`.
- Correct support for symbols such as `varinjlim`, `varprojlim`, degree,
  `mathscr`, upright `mathrm`, and boldsymbol-style input.
- Native commutative-diagram AST objects with directly editable formula
  vertices and semantic arrows between vertex IDs. Single-click the grid to
  create a vertex, drag from one vertex to another to create an arrow, or drag
  away from a vertex and back to create a direction-aware self-loop. Endpoint
  handles reconnect both ordinary arrows and self-loops. Insert one from
  `Insert -> Mathematics -> Commutative diagram` or type `\\cd` and Enter.

The commutative-diagram interaction and styling model is inspired by
[Quiver](https://github.com/varkor/quiver), which is distributed under the MIT
license. ATHENA's source representation and editor are independent of the
upstream TeXmacs graphics object model.

### Enunciations

ATHENA treats theorem-like environments as first-class document structure.

- Extended enunciation set: theorem, lemma, definition, proposition, corollary,
  conjecture, axiom, question, example, remark, caution, disambiguation,
  solution, proof, alternative proof, and more.
- Configurable rendering colors and presets.
- Block-level enunciation background painting across page, scroll, reflow, and
  PDF rendering.
- Solution rendering fixed to behave like remarks/proofs rather than exercise
  indentation.
- CJK line breaking in solution and enunciation contexts.
- Automatic enunciation and heading anchoring on save or during maintenance.
- Anchor updating when enunciation or heading titles change, while preserving
  UUID-backed link and transclusion reachability.
- Title extraction compatible with AOFM-style enunciations, including titled
  theorem/proposition starts and proofs paired with preceding enunciations.
- Native confirmation dialog for planned enunciation anchor changes.
- Display-first enunciation titles are kept left-aligned while display
  formulas remain centered.

### Obsidian / AOFM Conversion

ATHENA includes a converter for importing Obsidian-style mathematical vaults.

The converter supports:

- AOFM single-file and vault conversion command-line modes.
- `Vaultfile.json` generation.
- Model vault import for preferences and namespace data.
- Wikilink and transclusion conversion.
- Anchor generation and proof pairing.
- Callout-to-enunciation mapping.
- Markdown highlights and external links.
- Tables, images, SVG rendering through resvg, PDF links, and card links.
- Obsidian image width conversion.
- Optional generated titles, build warnings, and table of contents.
- Formula normalization, including semantic differential `d`, blackboard `i`,
  textual operator recognition, matrices, cases, aligned equations, integrals,
  limits, and delimiter cleanup.

### PDF Export And Covers

ATHENA can generate richer PDF output than plain converted notes.

- DataArt cover image generation for PDF export/preview.
- Namespace export with cover page, table of contents, hierarchy diagram,
  imported source documents, generated labels, and internal PDF jumps.
- Native deterministic surface generation rendered offscreen through VTK.
- Generated cover images live in temporary storage and are not saved to the
  vault.
- Correct PDF destination emission for labels, wikilinks, tables of contents,
  and exported namespace documents.
- Page-breaking fixes for highlighted ornaments, long proofs, enunciations,
  theorem-style backgrounds, and TeX-flavor page breaking.
- Optional build warnings and automatic table of contents for converted
  documents.
- Reverse-video mode is confined to document rendering, including pictures,
  cursor, and selection, instead of pretending to be a GUI dark mode.

### Vault Maintenance

ATHENA has modular headless vault maintenance support.

- Run an ordered stop-on-failure pass pipeline with per-pass reporting.
- Validate all `.ath` files before mutation and support `--check-only` health
  checks.
- Create zstd-compressed full backups.
- Limit the number of retained full backups.
- Preserve or purge pre-save histories by configured duration.
- Normalize known image/PDF assets and every structurally referenced in-vault
  asset to an `asset-UUID` name. Update image, hyperlink, card-link, include,
  sound, video, and animation references transactionally. Existing canonical
  `figure-UUID` names remain valid.
- Collect unreferenced managed assets of any file type into reusable `orphan/`
  directories with an `orphans.lst` map and hlinks in generated summaries.
  Ordinary files that ATHENA has never managed are left alone.
- Anchor enunciations and headings across the whole vault.
- Update stale anchors when titles change and preserve UUID-backed
  `map.sqlite` reachability for wikilinks and transclusions. Legacy TMDB maps
  are no longer supported.
- Parallelize read-only anchoring checks using a configurable reader process
  count and a sequential writer.
- Generate optional ATHENA maintenance summary pages and use them as one-time
  vault startup pages.

### Static Website Generation

ATHENA can generate a static website from a vault.

- Manage vault-scoped website definitions in the native Websites manager.
- Select exported documents and namespaces from the current vault.
- Generate an iframe-based desktop shell with Vault Explorer, Namespace
  Explorer, Outline, Global Search, Quick Switcher, window controls, and saved
  browser-side layout state.
- Generate standalone document pages with document titles, favicons, canonical
  links, descriptions, and extensionless HTTP URLs.
- Preserve mathematical structure, enunciations, transclusions, figures,
  table-like document bodies, MathJax output, and ATHENA logo macros during
  HTML export.
- Use vault rendering preferences for generated website colors.
- Optionally emit a valid `sitemap.xml` from a configured public base URL.
- Display website generation logs through an ANSI-capable native output pane so
  custom scripts can emit terminal control codes.

### Google Tasks And Cloud Todos

ATHENA can connect local documents to Google Tasks.

- Configure OAuth and token storage from Preferences -> Connectivity -> Google Tasks.
- View, create, and complete tasks in the Google Tasks ADS pane.
- Refresh tasks in the background and report connection/task updates through
  Qt toast notifications.
- Insert cloud todo lists in documents; items synchronize by normalized text
  with the configured Google Tasks list.
- Marking a cloud todo complete or incomplete in the document updates Google
  Tasks, and background refreshes reflect remote completion state back into the
  document.

### Continuous RAG

ATHENA indexes vault content locally for retrieval.

- Store the vault-local index in SQLite with FTS and optional vector
  embeddings.
- Parse `.ath` documents through ATHENA tree import rather than plain string
  scraping.
- Chunk by headings, enunciations, proofs, anchors, links, transclusions, and
  namespace context.
- Use llama.cpp embedding models for local embeddings and retrieval.
- Query the existing index through the local AUDMAP connection.
- Run the independent inference delegation backend with
  `ATHENA.bin -H --rag-server <vault-root>`.

### UI And Native Qt Work

ATHENA has moved much of the knowledge-work interface into native Qt.

- Qt 6 is the primary GUI path.
- Qt Advanced Docking System panes.
- Native Wayland docking for document panes through Qt's xdg-toplevel-drag path,
  with independent floating panes, taskbar-visible top-levels, system titlebars,
  and redocking between main and floating containers.
- Native Qt Preferences window with category sidebar.
- Vault Explorer.
- Namespace Manager.
- Namespace Explorer.
- Neighborhoods pane.
- Reverse Hierarchy Graph pane.
- Global Search.
- Page Properties pane.
- Paragraph pane.
- Metadata pane.
- Error Messages pane.
- Custom Styles Manager.
- Backup Viewer.
- Command Palette.
- Visual Studio-style buffer switcher.
- Google Tasks pane.
- Websites manager and website generation output pane.
- Native Qt dialogs for file selection, color picking, information messages,
  font selection, wikilink insertion, transclusion insertion, page properties,
  paragraph properties, metadata, and namespace workflows.
- Native Qt toast notifications.
- Desktop icon theme integration for toolbar icons.
- Startup splash progress reporting from real startup phases.
- KDE/Wayland HiDPI scaling, input-method cursor placement, and fractional-DPR
  repaint fixes for Qt 6.
- Reliable text toolbar dropdowns for document style, theme, font, and font
  size.
- Removal of legacy side tools, GUI-through-markup, old page/paragraph/metadata
  Scheme dialogs, and obsolete non-Qt GUI backends.

### Performance And Stability Work

Recent ATHENA work includes substantial low-level engineering:

- mimalloc integration and global allocation overrides.
- Boost-based namespace graph layout, removing the runtime Graphviz dependency
  from hierarchy graph rendering.
- spdlog-backed structured console and file logging.
- Ref-counting and tree/string/list performance improvements.
- Move semantics for core tree/string structures.
- Large-document stack and parser fixes.
- Font discovery caching.
- Startup warming for font-menu probes to avoid first-open font dropdown lag.
- Headless `--skip-fonts-cache` startup path for non-GUI RAG runs.
- Cache invalidation when package and style sources change.
- Shared-memory backed runtime temporary files.
- PDF/export fallback font safety.
- Large-enunciation typing responsiveness fixes.
- Resize, reflow, typewriter-mode, preview-scrollbar, and stylus-scrollbar
  stability fixes.
- Wayland fractional-scale scroll and centered-text repaint fixes.
- Resizable and reopenable ADS panes.
- Crash reporting through native dialogs.

## Build And Run

ATHENA development is currently centered on Linux with Qt 6. Native
KDE/Wayland is the primary maintained desktop path, and the launcher lets Qt use
the compositor-provided scale and native Wayland input context. Legacy non-Qt
GUI backends, Cairo rendering, Xfig support, and obsolete optional
font-rendering fallbacks have been removed from the maintained code path.

See [COMPILE](../COMPILE) for dependency installation and build instructions.
The recommended native Linux compiler is Intel oneAPI `icpx`.

After building from the repository root, copy the executable into this runtime
tree before running:

```bash
cp -f ../build_qt6/src/ATHENA.bin bin/ATHENA.bin
mkdir -p lib
cp -a ../build_qt6/x64/lib/libqt6advanceddocking*.so* lib/
./StartATHENA.qt6.wayland.sh
```

Redistributable Linux builds are produced through the scripted openSUSE
container/AppImage workflow under `tools/container-build`. The experimental
MinGW-w64 workflow under `tools/windows-deps` still requires native Windows
build and packaging validation. WSL2/WSLg runs the Linux build path rather than the
native Windows one.

## Compatibility

ATHENA is based on TeXmacs, but ATHENA documents and vault features are not
guaranteed to be readable by upstream TeXmacs. The reverse direction is more
likely to work: ATHENA can often open TeXmacs documents, but once ATHENA
features are used, the document may become ATHENA-specific.

## Status

ATHENA 0.4 is an active experimental system. It is powerful, opinionated, and
still changing quickly. Expect rough edges. Expect features to be deeper than
their polish. Expect the best experience on the developer's Linux setup.

## Licensing

ATHENA is free software under the GNU General Public License, version 3 or
later. See [LICENSE](../LICENSE), [COPYING](../COPYING), and
[ATHENA/COPYING](./COPYING).

Copyright (C) 1998-2026 Joris van der Hoeven and others.

Copyright (C) 2026 Nuaptan Felix Evalisk.
