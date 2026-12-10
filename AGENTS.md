# AGENTS.md

## Debugging Rules From the PDF Label Failure

This repository contains layered systems. When a bug crosses representation
boundaries, do not patch from intuition. Debug from evidence.

### Lessons From The Structured Wide-Accent Failure

- Preserve the exact live representation when debugging structured content.
  `WIDE(u, CONCAT(NAMED_SYMBOL(...)))` and `WIDE(u, NAMED_SYMBOL(...))` are not
  interchangeable summaries: a seemingly transparent wrapper can be the entire
  cause of a failed control-flow branch.
- When a real failing document is open and available for inspection, prefer its
  exact source tree, expanded tree and live boxes over a visually equivalent
  scratch reproduction. A modern input path can normalize away the historical
  structure that actually triggers the bug.
- Trace the first incorrect transition all the way through the active pipeline.
  For rendering bugs, inspect the semantic payload that reaches the box, not
  only the final geometry. An empty render descriptor or zero-width child proves
  the symbol was already lost before spacing and positioning code can matter.
- Before patching, state a falsifiable expectation for the suspected layer. If a
  spacing bug is suspected, first prove that the intended glyph or primitive is
  present. If it is absent, stop and move earlier instead of tuning layout.
- Treat a patch with no observable change as strong evidence that the active
  failing path was not reached. Do not stack second- and third-order fixes on
  top of an unproven hypothesis.
- Existing persisted documents define a compatibility contract. If a historical
  structured form is already stored in native files, the runtime must render it
  correctly without requiring vault-wide remigration unless the user explicitly
  requests a migration.
- After three consecutive attempts at the same bug without observable
  improvement, stop local hypothesis patching and escalate with the exact live
  tree, relevant boxes, control-flow evidence and current diff.

### What Went Wrong

- I treated symptoms as causes and patched the PDF/backend path before proving
  where labels disappeared.
- I blurred separate representations: source markup, expanded loci, lazy/bridge
  typesetting structures, page boxes, renderer callbacks, and final PDF objects.
- I accepted schema-specific fixes such as `export-label-*` checks too easily
  instead of preserving semantic boundaries.
- I added diagnostics at the wrong layer and initially interpreted missing
  diagnostics as a downstream failure instead of evidence that the code path was
  never reached.
- I declared partial progress too early when hyperlinks stopped becoming anchors,
  even though they still failed to become PDF links.

### Rules

- Define the relevant representations before explaining the bug: source tree,
  expanded tree, lazy/bridge structures, line items, boxes, renderer calls, and
  output-format objects.
- Find the first incorrect transition. Instrument boundaries in order and stop
  guessing once a boundary fails.
- Treat missing diagnostics as evidence that the instrumented path was not
  reached; move earlier in the pipeline.
- Keep semantic concepts separate: a hyperlink creates a clickable annotation; a
  label creates a destination; generated ids are not logical labels.
- Do not hardcode feature-specific naming schemes in lower layers. Export naming
  belongs in export code; rendering should consume semantic refs and anchors.
- When testing is permitted below, keep reproductions minimal. For PDF label
  failures, distinguish label-only, hyperlink-only, and combined cases.
- Read the exact function before stating intent. If asked what a function does,
  describe behavior from code, not from assumed design.
- Add diagnostics as temporary, scoped checks against concrete expectations.
  Remove them before calling the fix done.
- Preserve user changes and unrelated artifacts. Commit only the files needed for
  the fix.
- When the user challenges an explanation, re-check the code and the logs instead
  of defending a hypothesis.
- Treat user fury plus concrete evidence as signal. If the user supplies a
  minimal case, exact output, or a layer-specific question, follow that evidence
  immediately.
- If three consecutive attempts at the same bug fail to produce observable
  improvement, stop patching from local hypotheses. Proactively tell the user
  that the issue should be escalated to the Pro model, and prepare a prompt plus
  a source/log archive with all relevant context before making further fixes.

## Testing And Defensive Programming Policy

- **Never use Xvfb (including `xvfb-run`) for testing without the user's
  explicit permission for the current task.** An active goal, a compelling
  technical reason, or permission granted for an earlier task is not Xvfb
  authorization.
**Do not write or run tests unless one of these three conditions holds:**

1. You are working on an active `/goal` and the test serves that goal.
2. The user explicitly requests testing.
3. You are diagnosing a specific failure and static analysis cannot establish
   the cause, or the diagnosis requires dynamic tracing with GDB. Identify
   the unanswered question and collect only the runtime evidence needed.

- Otherwise, no unit tests, smoke tests, integration tests, or manual GUI
  checks. A request to implement or fix something is not a request to test it.
  For ordinary changes, build and deploy as needed; leave acceptance testing
  to the user. The author's own check is not independent acceptance testing.
- These exceptions permit testing; they do not require it or override an
  instruction not to test. None waives the Xvfb permission rule above.
- Avoid tests that repeat implementation constants, configuration tables,
  exact registry counts, trivial setters/getters or simple forwarding logic.
  Do not pursue test counts or coverage percentages as goals.
- Preserve useful checks for complex ownership, concurrency, persistence,
  recovery and representation transitions. Judge their actual assertions, not
  their filename or length. Remove obsolete migration acceptance checks when
  their supported workflow is retired, including registrations and instructions.
- Updating an existing assertion that contradicts an intentional behavior
  change does not require expanding the test suite or running it automatically.
- Debugging from concrete evidence remains required for uncertain failures.
  The reproduction guidance above is not a requirement to create a permanent
  test for every fix. Building and installing a requested binary is separate
  from running tests; do not build test targets incidentally.
- Excessive defensive programming is prohibited. Do not add speculative guards,
  fallback paths, repeated validation or compatibility layers for hypothetical
  states. Keep checks required by actual input contracts, ownership boundaries
  and data integrity; fix broken invariants at their source.
- Report honestly what was and was not built or tested, without treating the
  deliberate absence of unnecessary tests as unfinished work.

## Strict Commit Message Protocol

- A bare `git commit` request covers all pending workspace changes, not just
  the latest task. Review staged, unstaged and untracked changes, group them
  by purpose, and commit each group separately. Honor any explicit limits
  the user gives for a particular request.
- Before creating or amending any commit, read the full recent commit messages
  with bodies, not only one-line subjects, and follow the established project
  style.
- Commit messages must use the current project format:
  - a concise subject of the form `type: imperative summary`, where `type` is
    consistent with recent history, such as `fix`, `new`, `remove`, or
    `improve`;
  - a blank line after the subject;
  - concrete bullet points describing the actual changes and affected behavior.
- Do not create bare one-line commits for nontrivial code changes.
- Do not use a misleading type. For example, use `improve:` for improvements,
  `new:` for new features, `fix:` only for bug fixes, and `remove:` for removals.
- The commit body must mention the important functional surface of the change,
  not just a vague cleanup summary.
- If a commit message is wrong, amend it immediately before reporting success.

## Layer Ownership And Source-Of-Truth Fixes

- When evidence identifies the broken layer, fix that layer's source of truth
  first. Do not cover a bad theme, configuration, resource map, generated file,
  or preference value by adding compensating code in a lower or unrelated layer.
- UI styling bugs whose cause is CSS or theme data must be fixed in the theme
  CSS. C++ widget code may set structural invariants, but must not become a pile
  of local style overrides for values that are authored in shipped theme files.
- Resource selection bugs must be fixed in the resource map or packaged
  resources before adding fallback logic. Loader changes are acceptable only
  when the loader policy itself is wrong.
- Before patching around a symptom, search for existing declarative sources
  such as CSS, JSON maps, Scheme preferences, generated dependency patches, and
  startup scripts. If one of them owns the value, edit it directly.
- Avoid duplicate truth. If a value is changed in a source file, remove stale
  compensating overrides that were added while debugging, unless they protect a
  distinct invariant and are documented by code structure.
- Treat "I found the source but patched elsewhere" as a failed debugging
  transition. Revert that direction and move the fix to the source layer.

## Filesystem Search Safety

- Never run `find` from `/` or `/home/felix`. Large mounted drives are reachable
  below those roots and an unrestricted traversal can exhaust the Codex session.
- Restrict filesystem searches to the known repository or an explicitly named
  data directory. When the user supplies an exact path, operate on that path
  directly instead of searching a broader parent.

## Mature Implementations Before Approximate Replacements

- For a self-contained capability request, first investigate whether a mature,
  maintained implementation or library already exists. Prefer the established
  implementation even when it introduces a substantial required dependency;
  ATHENA does not prioritize being lightweight over correctness and quality.
- Do not hand-write an approximate substitute merely because it is quick or
  avoids adding a dependency. A partial C syntax highlighter, improvised parser,
  simplified layout engine, ad hoc protocol implementation, or similar
  "good enough" replacement is unacceptable when a professional implementation
  is available.
- Before implementing such a capability, document the existing implementations
  considered, verify their licensing and integration surface, and use the best
  suitable one as the source of truth. If none is suitable, explain the gap to
  the user before writing a new implementation.
- Treat "write something that looks approximately right" as a failed engineering
  decision, not as incremental progress. Do not leave the approximation in the
  worktree while switching to the proper implementation.

## Temporary Files

- Put scratch output in a task-owned temporary directory (use `mktemp -d`),
  not in a collection of loose files under `/tmp`.
- Remove temporary logs, screenshots, probes, profiles and document copies
  as soon as they are no longer needed. Clean up on failure or cancellation
  too. After a forced stop, the caller owns cleanup; do not rely on the
  killed process to run its exit handlers.
- Keep requested deliverables separate from scratch files. Delete only known
  task-owned paths, never everything matching a shared prefix in `/tmp`.

## Stopping Processes

- Once you decide a running task must stop, send `SIGKILL` immediately
  (`kill -9`). Do not request a graceful shutdown, send `SIGINT` or
  `SIGTERM` first, or wait for a grace period.
- Stop work whose result is already useless or will be obsolete before it
  finishes. In particular, if a source edit invalidates an in-flight build,
  kill the obsolete build and its compiler, linker and LTO workers before
  starting its replacement. The same rule applies to an unwanted Xvfb run.
- Target the task's dedicated process group when it has one; otherwise
  target its identified processes. Do not leave workers running by killing
  only the launcher, or kill unrelated sessions by matching a program name.

## Local Executable Deployment

- After every successful build of the `ATHENA.bin` application target, deploy
  the newly built binary locally as part of the same task without waiting for
  a separate user request. Do not deploy on a failed build or when only
  non-application targets were built.
- Trust a successful local file copy. Do not compute checksums or hashes,
  compare ELF build IDs, or run `cmp` after copying a file to verify the copy.
  Re-reading files just to prove a successful local copy worked is foolish
  and wastes I/O.
- On Linux, deploy rebuilt ATHENA binaries with
  `python3 tools/install-local-executable.py build_qt6/src/ATHENA.bin ATHENA/bin/ATHENA.bin`
  or `tools/deploy-local-runtime.sh`. Do not bypass this with `install`, `cp`, or
  a manual rename: the helper atomically replaces the installed executable,
  leaving active processes running on their
  existing executable mappings. Do not create archived executable copies or a
  `.retired/` directory during deployment; old build-tree outputs can be
  preserved explicitly when needed for debugging.

## System Package Installation Boundary

- Never install system packages without the user's explicit action or approval.
  If a required dependency needs `zypper`, `sudo`, root access, or another system
  package manager, stop and tell the user the exact package and command needed.
- Do not bypass that boundary by downloading RPMs, extracting development files
  into a temporary directory, creating a private package prefix, or otherwise
  emulating a system installation. This prohibition applies even when the files
  would remain under an ignored build directory.
- After identifying a missing system dependency, make no further dependency
  integration or feature implementation changes until the user confirms that
  the package is installed.

## Generated Native Command Interfaces

- Do not write or edit per-command C++ adapters, registration calls or a second
  command registry manually. Define native signatures in XML under
  `src/App/Commands/Interfaces/` and let the CMake `athena_commands` target
  generate direct C++ adapters.
- Do not restore the retired Scheme interpreter, glue or VM interfaces. Native
  implementations belong in separately compiled C++ files, not in generated
  adapters or XML code fragments. The generator must not gain command-specific
  exceptions.
- Read `src/App/Commands/Interfaces/README.md` before changing command
  bindings. Generated files belong in the build directory, not source control.
- Keep native implementation and thread/actor ownership outside the XML.
  Generated marshalling does not authorize GUI access or editor-state access.
- Inspect the generated adapter and build its consumer. Exercise native
  dispatch at runtime only when permitted by the testing policy above.
