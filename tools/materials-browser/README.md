# Materials browser lookup

This independent helper supplies Anna's Archive, LibGen and Z-Library metadata to
Preferences > Materials > File Lookup. Each source is independently
disabled by default. Each site's origin and the helper executable are configurable.
It uses Playwright Core (Apache-2.0) with its matching Chromium, rather than a custom
browser protocol implementation or a challenge solver. PDF files are not uploaded.

```
npm ci --prefix tools/materials-browser
node tools/materials-browser/node_modules/playwright-core/cli.js install chromium --no-shell
npm install --global --prefix "$HOME/.local" ./tools/materials-browser
athena-materials-browser [--providers libgen,zlibrary,anna] MD5 [MD5 ...]
```

Chrome opens visibly with its sandbox enabled, using a separate ATHENA-owned
profile. The site runs its
normal scripts. When manual verification is requested, the window is brought
forward and a `needs-user` event is emitted on stderr. After the user completes
the check, the pending lookup continues; closing the browser cancels it. A lookup
waits at most five minutes per source. Hashes and sources are processed serially
in one browser session. The first match ends the lookup for that hash; only a
miss or failure proceeds to the next enabled source. Closing the window cancels
the entire lookup, including in ATHENA. Run only one helper per profile at a time.

Each JSON line on stdout contains the requested `md5`, an overall `status`, and
`results` with a separate status for every queried provider. Results distinguish
`found`, `not-found`, `cancelled` and `error` (including timeout diagnostics).
Found records include `fields`, `creators`, `item_type`, `identifiers`, `scope`
and the source URL. HTTP errors and malformed pages are not reported as misses.

Before OCR, ATHENA tries the MD5 of each retained PDF revision, oldest first,
and the complete current file last. The local-only `--revision-ends PATH`
operation reads the PDF's xref chain using
[@peculiar/pdf-core](https://github.com/PeculiarVentures/pdf) (AGPL-3.0);
its parsed update views delimit the prefixes, including their EOF line endings.
An interior xref in a linearized base PDF is not a revision. ATHENA hashes the
original bytes without rewriting the PDF, then uses one browser session with
`--first-match` to stop at the first matching hash and provider. A full rewrite
cannot recover earlier bytes, and parse failures fall back to whole-file lookup.
For each hash, sources run in order:
LibGen, Z-Library, Anna's Archive (skipping disabled sources). The first match
is used directly, with its source URL retained in provenance. No cross-source
voting, merging or subsequent DOI/ISBN enrichment is performed for a hash match.
Author credits which Z-Library has split on commas are retained as one literal
credit. DOI values mislabeled ISBN by Z-Library are classified as DOI. ISBN is
supplementary metadata, not a requirement for accepting a match. Unmatched files
continue through local recognition and the other enabled metadata providers.
No book or paper downloads are performed.

## Provider interfaces

- Anna: `/md5/{md5}`. Read title/author attributes, publisher search value,
  publication summary, description and identifier links from the detail page.
  Related-edition ISBNs remain usable as bibliographic lookup hints. Its JSON
  database endpoint currently rejects non-members, so it is not a dependency.
- LibGen: `json.php?object=f&md5=...&addkeys=*`, followed by the referenced
  `object=e&ids=...&addkeys=*` edition and, for journals, `object=s&ids=...`.
  Verify both the returned file MD5 and the edition's file association. If a
  file names multiple editions, report that ambiguity rather than inventing a
  match; the other sources still run. The origin must serve the li-family API.
- Z-Library: `/md5/{md5}` redirects to `/book/...`. Read the detail page's JSON-LD
  using JSON.parse and its labeled property elements. Anonymous metadata lookup
  worked for the verified book and article; any required sign-in stays in the
  helper-owned browser, not in ATHENA preferences.

The browser's normal scripts handle automatic checks. Human checks are left in
the visible window. There is no custom challenge solver, personal-profile access,
credential export or browser sandbox disabling.

## Implementation references

Reviewed maintained clients before implementing the adapters:

- [Playwright Core](https://github.com/microsoft/playwright), Apache-2.0:
  used for browser launch, navigation, DOM inspection and lifecycle.
- [libgen-mcp](https://github.com/jmrplens/libgen-mcp/blob/main/internal/libgen/details.go),
  MIT: documents the file/edition API; its implementation is an internal Go
  package in a download-oriented MCP server, not a reusable Node browser client.
- [heartleo/zlib](https://github.com/heartleo/zlib), MIT: its EAPI requires account
  setup and uses an id/short-hash pair, not the PDF MD5. The public MD5 detail route
  supplies the required metadata without an additional account client.
- [Anna's source template](https://github.com/henrylzl/annas-archive/blob/main/allthethings/page/templates/page/aarecord.html),
  CC0-1.0: defines the semantic detail-page fields used by the adapter.

The adapters use those verified schemas with native JSON and browser DOM APIs;
they do not reproduce a browser protocol or attempt OCR/layout inference.

Focused parser checks (offline browser fixtures):

```
node --test tools/materials-browser/providers.test.mjs
```

The helper command must be on ATHENA's PATH, or its absolute executable path can
be set in Preferences. Each invocation handles one or more hashes; ATHENA
serializes helper invocations in a process to avoid profile contention. The
helper is installed separately, not bundled or downloaded by the C++ build.

`ATHENA_MATERIALS_CHROME` selects a Chrome/Chromium executable.
`ATHENA_MATERIALS_BROWSER_PROFILE` selects an isolated profile directory; never
point it at a personal browser profile. The default is under the XDG cache directory.
SIGINT/SIGTERM close the owned browser. No browser cookies are exported.

On Wayland the helper uses a unit browser UI scale and native Wayland output
scaling. This avoids Chrome for Testing multiplying KDE's fractional screen
scale by an additional UI scale. X11 and other platforms retain browser defaults.
