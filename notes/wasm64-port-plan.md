# ATHENA in Chrome: wasm64 port plan

2026-12-13, based on ATHENA 0.14. **Deferred, not scheduled.** This is a
design note, not a working build or a request to begin implementation.

## Scope and platform policy

Linux remains the primary platform, built with Intel oneAPI. Treat the web
target as an additional cross-build, like iPadOS and Windows. Target current
64-bit desktop Chrome only. Run the actual C++ editor, Qt Widgets, typesetter
and XML v3 document model locally. No wasm32 fallback, HTML editor rewrite
or remote desktop requirement. The existing Weston/WebRTC service in
`services/web/` is a different product path.

Select the platform **at compile time**. Extend `cmake/AthenaPlatform.cmake`
and the generated platform header with an Emscripten target, an explicit
wasm64 CPU policy and feature switches. Select sources and dependencies in
CMake before discovery; isolate browser implementations under
`src/Platform/Wasm/`. Reuse the iPadOS feature exclusions where applicable
without impersonating iOS or Unix. Do not introduce runtime platform dispatch
in the editor or typesetter. Permission grants, available storage and the
current document's resources are runtime inputs, not platform detection.

## First feasibility gate: toolchain and event loop

- [Chrome 133](https://developer.chrome.com/release-notes/133) shipped
  Memory64. Use real `MEMORY64=1`, not the lowered `MEMORY64=2` mode.
  [Qt 6.12.1's build helper](https://github.com/qt/qtbase/blob/v6.12.1/cmake/QtWasmHelpers.cmake#L26)
  has a WASM64 path. This is not evidence that our full combination works.
  Start with that Qt version and its documented Emscripten 5.0.5 pair;
  recheck versions when work resumes. Set the ABI from the first CMake
  configure for C, C++, dependencies and linking. Check pointer width in
  CMake and C++, and audit JS pointer conversions. No host ISA flags.
- Build static Qt from source with threads and native Wasm exceptions.
  ATHENA relies on C++ exceptions. Investigate JSPI for modal calls:
  [Chrome 137](https://developer.chrome.com/release-notes/137) shipped it,
  but [Qt's Wasm documentation](https://doc.qt.io/qt-6/wasm.html) describes
  experimental nested loops and different startup constraints for JSPI and
  exceptions. Establish working startup, exception unwinding, a modal
  dialog and worker handoff before committing to this combination. If
  necessary use asynchronous dialogs and explicit application lifetime;
  do not rely on cleanup after the main event loop returns.
- Serve over HTTPS (localhost for development), with COOP `same-origin`
  and COEP `require-corp` for SharedArrayBuffer. Package compatible resources
  on the same origin. Keep the GUI on the browser main thread.
- [Emscripten pthreads](https://emscripten.org/docs/porting/pthreads.html):
  prestart a bounded pool of workers. Audit `buffer_actor::ensure_started`,
  `wait`, `shutdown`, GUI calls to `invoke_buffer_actor`, RenderService and
  blocking Qt connections. The main thread must not wait for work that needs
  it to service a browser event. Preserve per-buffer serial ownership and
  thread-local invariants; do not assume arbitrary worker migration is safe.

## Dependency and UI boundaries

- Build an isolated target SDK and keep native host tools separate. Split
  unconditional dependencies and the broad `athena_body` source lists in
  `CMakeLists.txt` and `src/CMakeLists.txt`. Keep FreeType, HarfBuzz, ICU,
  math fonts, GMP and the required codecs. Ship a small startup resource set,
  fetch additional fonts and artwork on demand, and cache by version. Local
  font access is optional and permission-dependent.
- Preserve Qt Widgets, QPainter, Quick Switcher, menus and ADS panes.
  Qt treats the page container as a screen. Keep floating panes inside it,
  excluding native Wayland/X11 drag code at build time. Do not use browser
  popups for ordinary dialogs. Check IME composition, focus restoration,
  clipboard formats, drag/drop and the slideshow QQuickWidget separately.
- Keep desktop shortcuts where possible. Chromium registers Ctrl+Shift+O
  for Bookmarks but does not list it as a [reserved command](https://github.com/chromium/chromium/blob/main/chrome/browser/ui/accelerator_table.cc#L328).
  Cancel the browser default for handled, cancelable key events while
  preserving Qt dispatch. Do not assume Ctrl+W, Ctrl+T or Ctrl+Tab reach a
  normal tab. Keep menu access; consider standalone PWA installation later.
- Initially exclude native process launch, plugins, Codex/MCP helpers, local
  listeners, RAG inference, desktop watchdogs, print dialogs, terminal and
  external converters. Gate KDE, VTK, ncnn, ImageMagick, Ghostscript and
  desktop TLS dependencies. Retain PDF generation independently of printing.
  Scope remote services to browser-compatible HTTPS/WebSocket protocols.
  Resolve the Rust Materials static library separately: [Rust targets](https://doc.rust-lang.org/rustc/platform-support.html)
  do not provide a matching standard wasm64 Emscripten target.

## Vault storage

Use Chrome's [File System Access API](https://developer.chrome.com/docs/capabilities/web-apis/file-system-access)
to open a user-selected local vault without uploading or copying the whole
tree into RAM. Read on demand and write back to the authorized directory.
Bridge asynchronous handles to the existing file operations off the GUI
thread. Define save completion, permission loss, recovery, external changes
and concurrent access before enabling writes to an existing vault.

Keep documents, assets and authoritative vault data portable. Distinguish
user records, history and settings from rebuildable indexes. Use OPFS for
browser-local preferences and derived caches, not the only copy of user data.
Do not blindly open desktop databases through a virtual mount:

- Review [SQLite OPFS VFS and WAL limitations](https://sqlite.org/wasm/doc/trunk/persistence.md)
  for Materials, document history and synchronization. Establish database
  ownership, locking and cross-tab coordination; avoid multiple writers.
- Replace or omit LMDB-backed node location, shaping and ProofTrack caches
  initially. The desktop node index reserves a 16 GiB **mapping**, not
  16 GiB of resident RAM. That alone matches the current 64-bit
  [V8 Memory64 ceiling](https://github.com/v8/v8/blob/main/src/wasm/wasm-limits.h#L42)
  for one linear memory. Wasm64 does not supply desktop mmap semantics.

## Order when resumed

1. Establish the Qt/wasm64 toolchain and event-loop combination above.
2. Bring up a single editable .ath document with real fonts, math input,
   selection, undo, save and reopen.
3. Add directory-backed vaults, indexes, search, wikilinks and transclusion.
4. Restore Materials, export, slides and remote services independently.
   Do not weaken Linux behavior to make a secondary target compile.
