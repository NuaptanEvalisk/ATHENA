# ATHENA MCP bridge

The bridge is an external AUDMAP C++ SDK client. MCP transport, initialization,
tool discovery and HTTP session lifetime use upstream cpp-mcp (MIT,
https://github.com/hkr04/cpp-mcp, revision
4ab98975bd79c3ec86bd4f0b466b990b575a63f0). The official Go SDK would
require an additional ABI layer around the C++ AUDMAP client. Neither the
editor nor its resource adapters are dependencies of this executable.

## Desktop

Open **Preferences > Connectivity > Local MCP** (or **OpenAI Tunnel**). Set the port,
entry policy, resource commands and confirmation policy, then **Apply and
start**. Leave the target descriptor blank to use this editor. The initial
grant permits reads below the active buffer; it does not permit editing or
vault-wide searches. Each profile has a separate bridge, credential and grant.

For Local, configure the MCP host for Streamable HTTP at
`http://127.0.0.1:48727/mcp` and use **Copy bearer token** for its bearer
authentication setting. The token changes when the profile restarts. The HTTP
endpoint belongs to the bridge, not the editor's web server.

For Tunnel, enter the Tunnel ID and an authorized runtime API key, then select
**Apply and start**. The key stays visible in a plain text field and is saved
in the user's local MCP profile. The GUI passes it to the bridge through the
environment. The bridge runs the bundled OpenAI `tunnel-client-runtime run` with its private MCP URL
and upstream credential. The Platform tunnel and workspace association must
already exist; the watcher process does not create them.

The packaged runtime comes from [OpenAI's v0.0.22 release](https://github.com/openai/tunnel-client/releases/tag/v0.0.22).
The Linux x86-64 archive is vendored for offline builds; other supported build
targets use the pinned upstream asset for their architecture. Distributions
include its Apache-2.0 license, NOTICE, dependency notices and SBOM.

## Independent launch

With `ATHENA_MCP_TOKEN` set to a private random token, run:

```sh
athena-mcp --audmap-endpoint /run/user/1000/athena-audmap-PID-XXXXXX/connection.json \
  --identity "$HOME/.config/athena-mcp/client.json" --port 48727
```

Use a separate identity per simultaneous connection. The target instance owns
authorization: pointing to B from A does not transfer A's approved grant
to B. A manually launched identity goes through B's AUDMAP authorization.
To use Tunnel independently, also pass `--tunnel-id ID` and optionally
`--tunnel-client PATH`. The bridge accepts `CONTROL_PLANE_API_KEY` or the
Linux keyring. Do not pass secrets as command-line options.

## Working with agents

1. Call `athena_audmap_permissions` to see the **target's** grant, not the
   launcher's desired settings. Prefixes match complete parsed selector steps,
   including the prefix itself. They restrict entry routes, not the identity of
   a document or the meaning of handles. Resource masks also govern intermediate
   occurrences and each command. A target predating grant introspection is
   reported as such rather than assumed unrestricted.
2. Call `athena_audmap_help` for the AUDM grammar, AUDMAP API, domain commands
   and REPL manual. Follow its pages to read the entire manual.
3. Use `athena_audmap_action` with e.g.
   `{"action":"resolve","selection":"@/buffers/@/document/body/??($tag = \"slide-page\")","projection":"LEAVES"}`.
   The result contains the ticket and `[handles,truncation_reasons]`. FULL
   instead includes parent handles. Multiple tickets can coexist. The MCP
   ticket is an opaque string: copy it unchanged, even if the transport opens
   another session. It belongs to this bridge instance and expires after
   30 minutes of inactivity or when the bridge stops.
4. With a returned ticket and handle, use e.g.
   `{"action":"operate","ticket":"<ticket returned by resolve>","handle":"4","command":"get","parameters":{}}`.
   For document or node handles, change `command` to `get_latex` or `get_html`
   to read the selected content as a string in `latex` or `html` instead of
   the native `tree`. Use `get` for lossless editing.
   `inspect` discovers responder commands; the bridge does not filter command
   names. A ticket stays bound to its original occurrences even if focus changes.
5. `ask` takes a ticket and optional operation ID. Use it to recover a pending
   result rather than repeat a write. `lineage` is optional. `release` discards
   a finished operation result, `cancel` cancels an unresolved ticket and
   `finish` retires a resolved ticket. No wire opcodes need to be supplied.
   Handles and operation IDs can be passed as decimal strings. For exact binary values, use base64
   MessagePack `parameters_msgpack` or request `result_msgpack: true`.

Vendoring notes: only cpp-mcp's server portion is used. It shares the SDK's
nlohmann JSON headers, uses its own HTTP/base64 headers and applies bearer and
Origin validation to incoming HTTP requests before dispatch.
