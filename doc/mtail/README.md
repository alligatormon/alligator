# Mtail Module in Alligator

This document describes the new `mtail` module in Alligator.

The module is implemented in `src/amtail` and uses the embedded `amtail` library from [amtail](https://github.com/alligatormon/amtail). It provides a Google mtail-like execution model for turning log lines into metrics directly inside the Alligator C codebase.

## What It Does

- Compiles mtail programs from files (`.mtail` scripts)
- Stores compiled programs as named contexts
- Processes incoming log lines with a selected program
- Maintains per-context parser state between lines
- Exports counters/gauges/histograms as regular Alligator metrics
- Optional **transformed logs** via `emit_log(...)` when the aggregate/entrypoint has `log_channel_out` (Alligator extension; not stock mtail)

## Runtime Model

There are two main parts:

1. **Program registry** (`mtail` contexts):
2. **Log ingestion path** (`entrypoint` with `handler mtail`):
   - Input data is split by newline
   - Each complete line is executed in the VM
   - Incomplete line tails are buffered and prepended to the next chunk
   - VM variables are converted to Alligator metrics
   - Full variable export (for metric **TTL** refresh on idle series) runs on the first chunk and then at least every **`mtail_full_export_interval`** seconds; between those, only touched variables are exported (see [mtail configuration](configuration.md#mtail_full_export_interval))
   - Expired VM values are reclaimed under the owning context lock both on ingest and by the periodic housekeeping GC; removed visible series are deleted immediately and are not resurrected by a later full export

## How Script Selection Works

When handling an input stream:

1. If `entrypoint.mtail` is set, that value is used as a program name.
2. If no named context is found but `entrypoint.mtail` is present, Alligator attempts lazy load using that name and script path.
3. If still not found, it falls back to any available loaded mtail context.
4. If there is no compiled script, parsing fails for that payload.

## Labels

If an mtail variable uses `by ...`, the module builds labels from the variable key.

Current implementation supports:

- constant label values
- variable substitutions (for example, `$httpcode`) resolved from VM variables

This allows mtail scripts to produce dimensional metrics that appear as normal labeled Alligator metrics.

## emit_log (transformed logs)

Alligator extension (not stock Google mtail). With `log_channel_out` on the aggregate:

```
counter lines_total

/error=(?P<msg>.*)/ {
  lines_total++
  emit_log($msg)
}
```

`emit_log` sends a prepared string to `log_channel_out`. Without a call, only metrics are exported.

## hidden (no metric export)

`hidden` on a variable skips metric export. `const` is hidden by default. `text` is not exported. `emit_log` still runs, so a script can parse a line into a log document and produce no series:

```
hidden counter scratch

/error=(?P<msg>.*)/ {
  scratch++
  emit_log($msg)
}
```

A script with only `emit_log` and no `counter` / `gauge` / `histogram` also exports nothing.

## Variable State, `del`, `limit`, and TTL

Bounded amtail maps use the Google mtail programming model. The supported syntax is:

```mtail
hidden text campaign_id_by_queue by queue_id limit 100000

# write and schedule expiry
campaign_id_by_queue[$queue_id] = $campaign_id
del campaign_id_by_queue[$queue_id] after 48h

# immediate removal
del campaign_id_by_queue[$queue_id]
```

Semantics:

- `del variable[$key]` immediately removes one expanded entry. Deleting a missing key is a no-op and does not allocate an entry.
- `del variable[$key] after duration` attaches an expiry deadline to an existing entry; it does not delete it immediately and does not count as a value write. Writes refresh the deadline. Reads do not extend TTL.
- `limit N` bounds the number of expanded entries per declaration. The limit counts only live entries: expired values are reclaimed synchronously before LRU eviction when a new entry is created at capacity. Creating an entry at capacity evicts the least-recently-used live entry. Reads and writes refresh LRU recency, while TTL is based only on the last write.
- `del ... after duration` accepts Go-style duration literals: units `ns`, `us`, `µs`, `μs`, `ms`, `s`, `m`, and `h`; compound values such as `1h30m`; and fractional values such as `1.5h`. Values are stored internally as nanoseconds.
- Durations use a monotonic processing clock (not log timestamps and not wall-clock time), so historical timestamps cannot expire values prematurely.
- Reads (and misses) are non-inserting. A missing or expired read returns the type's empty value (`0`, `0.0`, empty string) and overwrites the destination register, so stale captures are not reused. A read never creates an entry.
- Expiry is checked on lookup and when inserting at capacity; periodic GC reclaims values that are never read again. Reclamation cadence affects only how long physically unused expired slots may linger when no lookup or insert occurs; logical absence and `limit` enforcement do not wait for periodic GC.
- VM state expiry is independent from Alligator's exported metric TTL and `mtail_full_export_interval`. Removing a visible value (explicit `del`, expiry, or eviction) immediately removes its exported counter/gauge/histogram series, including all histogram components. A later full export cannot resurrect it.
- `hidden` maps keep internal state and can be bounded with `limit`, but do not export per-key series (for example, no `queue_id` label and no per-queue metric series).
- Reloading or replacing a program starts a fresh VM state generation: old variable stores and exported series are removed, and correlation state is not preserved across reload or restart.
- Each loaded context has its own lock and state. Separate contexts are independent; operations on one context are serialized.
- Low-cardinality lifecycle metrics are exported per program/context/variable and removed with the owning context: `alligator_mtail_variables_entries` (gauge), `alligator_mtail_variables_deleted_total`, `alligator_mtail_variables_expired_total`, and `alligator_mtail_variables_evicted_total` (counters). They never include map key values such as `queue_id`.

## Thread Safety

Each loaded mtail context has its own mutex and script generation.
Execution of one context is serialized by this lock to keep bytecode state, variable lifecycle changes, and line-tail buffering safe. Replacing or deleting a program is synchronized with active handlers and deferred destruction keeps old VM state alive until users finish. Separate contexts do not share VM state or lifecycle counters.

## Logging and Debugging

The mtail context supports per-stage log levels:

- `log_level_parser`
- `log_level_lexer`
- `log_level_generator`
- `log_level_compiler`
- `log_level_vm`
- `log_level_pcre`

Additionally, if entrypoint log level is debug, Alligator can dump mtail VM variables during processing.

## Related Documents

- [mtail configuration](https://github.com/alligatormon/alligator/blob/master/doc/mtail/configuration.md) - full configuration reference
- [mtail examples](https://github.com/alligatormon/alligator/blob/master/doc/mtail/examples.md) - practical end-to-end examples
- [Google mtail language reference](https://google.github.io/mtail/Language.html) - syntax and semantics of mtail programs
