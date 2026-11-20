# Overnight UI work, 2026-11-20

This is the bounded checklist for the active 15-item goal. Completion means all
requested items are implemented, uncertain paths verified, related changes
committed, and the application built and deployed. Do not treat the first batch
as completion of the goal.

## Status

- [x] Wikilink templates: named placeholders on UUID paths and style-owned source counters (`bc359658b`); focused counter test passed.
- [x] Color controls/preset refresh: shared swatch helper and explicit refresh (`5d7e2228b`).
- [x] Custom enunciation presets: atomic per-user JSON, builtin names protected (`5d7e2228b`).
- [x] AUDMAP REPL font/theme: persistent QTermWidget fonts/schemes (`5d7e2228b`).
- [x] Statistics dialog: document and selection counts together (`9f58efd9f`).
- [x] ProofTrack context menu: navigation and owning-proof unlink, right-button dispatch (`c0d38d798`).
- [x] Image properties ADS pane and flat commands (`dd304b138` plus final feedback fix). GDB identified a legacy setter missing editor notifications. Xvfb verified source changes and resizing from 5 cm to 8 cm with the dock retaining focus; both bitmap geometry and displayed fields update. Narrow panes keep inputs below labels.
- [x] Formatting toolbar: distinct Colibre icons and adjacent direct formatting (`5d7e2228b`), visible in isolated GUI.
- [x] Scrollbar: canvas-local pointer and no Reflow page commands (`5d7e2228b`); Qt standard action labels verified.
- [x] AI completion: reproduced whole-document selection hang, GDB proved search_upwards loops above root. Root bounds, source preservation and asynchronous delivery verified (`dd304b138`).
- [x] Ask AI: rendered math preview and explicit insertion verified in Xvfb with a local fake bridge (`dd304b138`). No paid model request was made.
- [x] Realtime maintenance: ordered per-source pipeline and Preferences (`d9d128903`); actual plugin subprocess context/reply/restart-isolation check passed, and ordering controls verified in Xvfb. Independent index workers retain their own lifecycles.
- [x] Plugin permissions: width-aware delegate row measurement (`5d7e2228b`); targeted Qt probe verified wrapping/height behavior.
- [x] Selection import/export: removed redundant Formats submenu (`9f58efd9f`).
- [x] Document source tools audit: `notes/document-source-tools-audit-2026-11-20.md` (`5d7e2228b`).

## Build

Latest application build deployed with the supported helper, byte comparison passed:
`5b2b17c16e2b1d27b6fae196877a11b62a5196ec`.
This includes the final image notification and hook availability changes.
Source-counter and plugin subprocess checks passed. AI interaction checks used a
local fake bridge, not a live model. A full-vault third-party hook run was not
performed. No broad regression suite was run.

## Implementation findings

- Wikilink legacy formatter is in `QTMVaultWikilinkWizard.cpp`; crucially the
  UUID selection and search paths bypass it completely. Do not just extend the
  legacy formatter. Source-field values must come from actual metadata, not
  parsing the list label. Source numbering must use the existing counter/render
  source of truth, not a new approximate counter.
- `qtm_codex_completion_options` is now asynchronous. Completion delivery no longer
  waits on the actor mailbox from the GUI. The old hang report was truncated, but
  isolated reproduction produced the exact live stack: start_completion -> go_to
  -> prepare_cursor_environment -> search_upwards(HYBRID), with ancestor p empty
  above nonempty rp. That loop is fixed, and completion on the same whole-document
  selection now preserves text and inserts the returned formula in the next paragraph.
- The figure traversal previously dropped math metadata. Preserve it, and normalize
  LaTeX imports at the native conversion boundary; otherwise generated rsup fails v3
  encoding and subsequent math selections cannot be exported back to the model.
- Realtime enunciation maintenance is in `QTMContinuousMaintenance.cpp`. Its
  per-source pipeline now checkpoints the next step while awaiting hook replies.
  Other index workers retain independent lifecycles.
- Image commands and hidden fields are provided by
  `QTMFocusSpecialCommands.cpp`. Persistent pane updates need source identity
  checks, not unconditionally editing whatever happens to be focused later.

Untracked `ATHENA/documentation/` predates this task; leave it untouched.

## Plugin hook contract

Preferences stores `vault realtime maintenance steps` as an ordered JSON array.
The builtin step is `{"builtin":"enunciations"}`; hooks identify a manifest
command with `{"plugin":"package.id","command":"command.id"}`. Each step
can be disabled with `"enabled":false` without losing its position.

Hooks use the ordinary authenticated plugin subscription, with the command's
manifest parameters plus a `maintenance` object containing `vault` (absolute
root), `incarnation`, `path` (vault-relative source) and `revision` (opaque
scheduler checkpoint). This checkpoint is not an AUDMAP edit precondition:
plugins must obtain a current source snapshot and use normal guarded AUDMAP edits.
Permissions and manual/automatic plugin startup policies are unchanged.

Commands must be idempotent and reply through the existing subscription `reply`
operation. Later stages wait for an OK reply; ERROR leaves the stage unfinished.
Only one hook command is in flight. A slow/unresponsive plugin is not repeatedly
enqueued, and waiting does not block the GUI or BufferActor. Stopping/restarting
the plugin retires its launch-scoped request, allowing a retry. A changed source
is checked again; the worker never treats arbitrary concurrent edits as processed.
