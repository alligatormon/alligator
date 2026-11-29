# Developer logging guide

Alligator diagnostics go through the functions in `src/common/logs.h` / `src/common/logs.c`. Do not use `printf` / `puts` / `perror` / `fprintf(stderr)` for operational logs, and do not wrap log calls in `if (log_level …)`.

Operator-facing destination and channel configuration is documented in [configuration.md](configuration.md) (log levels, `log_dest`, `log_channel`, raw/out sinks).

## APIs

| Function | When to use |
|----------|-------------|
| `glog(priority, fmt, …)` | Global / no `context_arg` (startup, config parser, modules without a carg) |
| `glog_force(priority, fmt, …)` | Always emit at the given priority (ignores process level). Used for startup banner and forced diagnostics |
| `carglog(carg, priority, fmt, …)` | Anything with a `context_arg *` (aggregates, entrypoints, probes, parsers) |
| `carg_or_glog(carg, priority, fmt, …)` | Null-safe: behaves like `carglog` when `carg` is set, else like `glog` |
| `langlog(lo, priority, fmt, …)` | Lang module only (`lo->log_level` / `lo->log_level_defined`); default channel (no `[key]` prefix) |
| `cslog(priority, fmt, …)` | Chrome CDP module only (`chromecdp` log_level); default channel (no `[key]` prefix) |

Shipping user/transformed data is separate: `carglog_raw`, `carg_emit_log`, `carg_emit_log_document` (see configuration.md). Do not use those for diagnostics.

## Levels (`L_*`) and semantics

| Priority | Use for |
|----------|---------|
| `L_OFF` (0) | Silence. When set explicitly on a context/module (`log_level_defined=1`), logging is off for that scope |
| `L_FATAL` | Unrecoverable startup abort (rare) |
| `L_ERROR` | Failures that stop or break the current operation (connect refused, TLS protocol error, alloc failure, fatal parse) |
| `L_WARN` | Degraded / skipped / unexpected but continuing — **timeouts**, reconnects, recoverable skips |
| `L_INFO` | Lifecycle milestones (listen, scrape start/end, SD add/remove) — not per-metric or per-record |
| `L_DEBUG` | Per-request or parser step without payloads (lengths, status codes, host/key) |
| `L_TRACE` | Field-level detail; prefer key, sizes, status — not full bodies or credentials |

Gating: a message is emitted when configured `level >= priority`.

### Default process level

The process default is **`error`** (`L_ERROR`). Startup prints the effective configuration via `glog_force(L_INFO, …)` so operators still see `level=`, `dest=`, `format=`, and channel count even at the default.

### Inheritance vs explicit OFF

- Context / lang / chromecdp without an explicit `log_level` inherit `ac->log_level` (`log_level_defined == 0`).
- Explicit `log_level: "off"` sets `log_level_defined = 1` and silences that scope (it does **not** fall back to the process level).
- Helpers: `carg_effective_log_level()`, `carg_set_log_level()`, `log_level_parse()`.

Unknown level names are rejected (`log_level_parse` returns 0). CLI `-l`, API config, amtail/vrl compiler verbosity, lang, action, and chromecdp all use the same parser and report errors instead of silently disabling logging.

## Output formats

| Format | Behavior |
|--------|----------|
| Plain (default) | Optional timestamp, then `level=<name> `, optional `[key]` / `[channel/key]`, then message |
| Syslog (`FORM_SYSLOG`) | RFC-style `<pri>Mon DD HH:MM:SS host alligator: `, then `level=<name> `, context prefix, message |
| JSON (`log_format json`) | Structured document with severity and message fields |
| Elastic / ECS (`log_format elastic`) | ECS-shaped document; HTTP destinations use bulk NDJSON |

Plain and syslog always include `level=` so collectors can filter without requiring JSON mode.

Embedded CR/LF in dynamic values are collapsed to spaces so one logical event stays one physical line. Oversized messages grow a heap buffer; typical lines use a stack buffer (no unconditional 8 KiB allocation).

## Message format convention

Use `subsystem: action key=value …` — structured key=value pairs, not pointer dumps.

```c
carglog(carg, L_ERROR, "tcp client: connect failed key=%s host=%s port=%s error=%s\n",
    carg->key, carg->host, carg->port, uv_strerror(status));

carglog(carg, L_WARN, "postgresql: timeout key=%s host=%s timeout_ms=%"u64"\n",
    carg->key, carg->host, carg->timeout);
```

- Stable subsystem names: `tcp client`, `tcp server`, `tls`, `postgresql`, `mysql2`, `process`, `vrl`, `log`, …
- Prefer `key=`, `host=`, `port=`, `error=`, `timeout_ms=`, `*_len=` over free prose.
- End every format string with `\n`.
- Do **not** write `if (ac->log_level > N) printf(...)`. Call `glog` / `carglog` and let them gate.
- Keep an outer level check only when it gates expensive work (not the log call itself).

## Security

- Do not log passwords, tokens, full SQL/command bodies, TLS plaintext, or arbitrary protocol payloads at INFO/DEBUG.
- Prefer metadata: `query_len=`, `body_len=`, `plain_len=`, `tls_len=`.
- URLs that may contain credentials: use `mask_password()` before logging.
- Bounded previews (when genuinely needed at TRACE): `log_printable_preview()` — printable ASCII only; CR/LF collapsed; binary → `[binary N bytes]`.
- Dry-run actions log short metadata only (no command/SQL text).

## Performance

- Level gate runs before formatting.
- Sync FD/UDP paths format into a ~2 KiB stack buffer when the line fits; heap only for oversized lines or async sinks (TCP/HTTP/Kafka) that need an owned buffer.
- Prom-type registration for `alligator_log_channel_*_total` is cached after the first update (avoids repeated family setup). Counters still update immediately per event for correctness under concurrent scrape/serialize.
- `log_channel_write` retries `EINTR`, distinguishes sent / dropped (`EAGAIN`) / error, and does not treat failed file opens as success.

## Rules

1. Prefer `carglog` when a `context_arg *` exists; otherwise `glog`.
2. End every format string with `\n`. Include `carg->key`, host, `errno` / `strerror`, or `uv_strerror` when useful.
3. Do **not** write `if (ac->log_level > N) printf(...)`.
4. Do not confuse config serialization (`log_level_defined` in `config/get.c`) with diagnostic logging.
5. Leave CLI `--help` / usage text and test-harness stdout alone.

## Before / after

```c
/* before — bypasses channels, formats, and L_* semantics */
if (carg->log_level > 0)
	printf("no arg 'module' in query '%s'\n", http_data->uri);

/* after */
carglog(carg, L_WARN, "http: missing_arg name=module uri=%s\n", http_data->uri);
```

## What you see at each level (typical aggregate scrape)

| Level | Example |
|-------|---------|
| `info` | `tcp server: listening host=0.0.0.0 port=9100 tls=0` · `alligator: logger initialized level=error dest=stdout …` |
| `debug` | `tcp client: connecting key=… host=…` · `tls: write_done key=… tls_len=…` |
| `warn` | `tcp client: timeout key=…` · `postgresql: timeout key=…` · `icmp: timeout host=…` |
| `error` | `tcp client: connect failed key=… error=…` · `tls: SSL protocol error key=…` |

## CI checks (`clang-tidy`)

Custom checks in `linters/` (built into `alligatormon/clang-tidy` via `misc/Dockerfile.clang-tidy`):

| Check | What it catches |
|-------|-----------------|
| `misc-alligatorLogPointer` | `%p` in diagnostic logs at `L_INFO` and above (allowed at `L_DEBUG`/`L_TRACE`) |
| `misc-alligatorParserInfo` | `L_INFO` in `src/parsers/*.c` (allowlist for scrape milestones) |
| `misc-alligatorFunctionDeprecated` | `printf` / `puts` / raw `strcspn` |
| `misc-alligatorIfStmt` | `if (log_level …)` manual gating |

Run locally: `cmake --build build --target alligator_lint` (or the `_lint` target for your binary name).

Suppress a false positive: `// NOLINT(misc-alligatorParserInfo)` on the log line.

## Anti-patterns

- Manual `if (log_level > N)` with `printf` / `puts` / `perror`
- Logging full request/response bodies or SQL at `L_INFO` or `L_DEBUG`
- Using `glog` when a `carg` is available (loses per-context channel and `[key]` prefix)
- Treating numeric levels as an old `0/1/2/3` scale — always pass `L_*` enums
- `%p` at `L_INFO` and above
- Relying on `get_log_level_by_name` for new config paths (use `log_level_parse` and report errors)
