# Mtail Configuration

This page documents how to configure the `mtail` module in Alligator.

## Overview

You typically configure mtail in two places:

1. `mtail { ... }` block: registers and compiles mtail scripts
2. `entrypoint { ... }` block: receives input and assigns `handler mtail`

Both can be provided via static config or dynamic API payloads.

## `mtail` Context

The `mtail` context defines a named script program.

### Required Fields

- `name` - unique context key
- `script` - path to the mtail script file

### Optional Fields

- `key` - optional user key (stored with context)
- `log_level_parser`
- `log_level_lexer`
- `log_level_generator`
- `log_level_compiler`
- `log_level_vm`
- `log_level_pcre`

All `log_level_*` fields accept regular Alligator log-level names.

### Example

```
mtail {
    name nginx_mtail;
    script /etc/alligator/mtail/nginx.mtail;
    log_level_vm debug;
}
```

## Entrypoint Integration

To process incoming payloads with mtail:

- set `handler mtail`
- set `mtail <name>` to bind this entrypoint to a named mtail program

### Minimal Example

```
entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail nginx_mtail;
}
```

### Useful Optional Entrypoint Fields

Commonly useful with mtail pipelines:

- `log_level` - parser/log verbosity for entrypoint runtime
- `namespace` - prepend metrics namespace
- `env` - pass environment values used in request generation
- `allow` / `deny` - network ACLs
- `tls_certificate` / `tls_key` / `tls_ca` - TLS listener settings
- `mtail_full_export_interval` - how often to run a full mtail variable export for **metric TTL refresh** (see below)

## `mtail_full_export_interval`

After each ingest chunk, Alligator exports mtail VM variables to metrics. For performance it usually exports only variables **touched** in that chunk. Idle label series still need an occasional **full** export so `metric_add` runs for every variable and refreshes the expire-tree TTL (same idea as global `ttl`).

This parameter sets the **minimum wall-clock interval in seconds** between those full exports.

### VM variable lifecycle vs exported metric TTL

These are two separate mechanisms:

| Mechanism | Controlled by | Clock | Effect |
|-----------|--------------|-------|--------|
| VM entry lifecycle (`del ... after`) | mtail script | Monotonic processing time | Removes the in-memory map entry and its exported series after the last write + duration |
| `limit N` LRU eviction | mtail script declaration | Access order | Reclaims expired entries first, then synchronously evicts the least-recently-used live map entry when capacity is exceeded |
| Exported metric TTL / full export | `mtail_full_export_interval` and Alligator metric TTL (`ttl`) | Wall-clock | Refreshes or expires Alligator metric series on idle streams |

`mtail_full_export_interval` only controls how often Alligator refreshes **metric TTL** by exporting every remaining variable. It does not keep deleted, expired, or evicted VM values alive, and a full export scans only entries still present in the VM store. Expiry GC runs under the context lock during ingest and from periodic housekeeping; lookup and insert-at-capacity check expiry immediately, independently of GC schedule.

`del ... after` durations in scripts accept Go-style literals: `ns`, `us`, `µs`, `μs`, `ms`, `s`, `m`, `h`, compounds such as `1h30m`, and fractions such as `1.5h` (stored as nanoseconds).

Explicit deletion, TTL expiry, and LRU eviction all remove the corresponding visible Alligator series immediately (counter, gauge, histogram buckets/sum/count, with labels, transforms, and namespace applied). `hidden` maps have no exported per-key series, so only their internal state and lifecycle counters change.

Reloading a program (creating/replacing an mtail context with the same `name`) starts a new VM generation: old variable stores and exported series are removed, `amtail_variables_prepared` is reset, and correlation state is not preserved. The same cleanup runs when a context is deleted.

Low-cardinality lifecycle metrics are available with labels `program`, `context`, and `variable` (declaration name, never key values such as `queue_id`):

- `alligator_mtail_variables_entries` (gauge)
- `alligator_mtail_variables_deleted_total` (counter)
- `alligator_mtail_variables_expired_total` (counter)
- `alligator_mtail_variables_evicted_total` (counter)

These series disappear when their context generation is reset or the context is deleted.

### Behaviour

- **Default:** if the option is omitted or set to an invalid value, the interval is **10 seconds** (same as omitting the field in JSON / plain config).
- **Valid range:** `1` … `86400000` seconds (values outside this range are ignored; default applies).
- **Accepted forms** (same as entrypoint `ttl`):
  - JSON **integer** or **real** (seconds).
  - JSON **string** with human duration units, for example `"120s"`, `"2m"`, `"1h"` (parsed via `get_sec_from_human_range`).

### Where to set it

| Source | How |
|--------|-----|
| Plain **entrypoint** | `mtail_full_export_interval 120;` (numeric token, seconds) |
| Plain **aggregate** | `mtail_full_export_interval=120` inside the aggregate line (same `key=value` style as `ttl=`) |
| API **entrypoint** JSON | `"mtail_full_export_interval": 120` or `"mtail_full_export_interval": "2m"` |
| API **aggregate** JSON | same key on the aggregate object passed to `context_arg_json_fill` |

The value is stored on the parser **`context_arg`** for that entrypoint or aggregate, so each stream can use its own interval.

### Plain entrypoint example

```
entrypoint {
    udp 0.0.0.0:5140;
    handler mtail;
    mtail myscript;
    mtail_full_export_interval 120;
}
```

### API entrypoint example

```
{
  "entrypoint": [
    {
      "udp": ["0.0.0.0:5140"],
      "handler": "mtail",
      "mtail": "myscript",
      "mtail_full_export_interval": "2m"
    }
  ]
}
```

### Aggregate example (plain)

```
aggregate {
    mtail udp://127.0.0.1:5140 mtail_full_export_interval=90 name=myscript;
}
```

## API Configuration

Mtail contexts are supported by the v1 API payload under `mtail`.

### Create or Update

```
{
  "mtail": [
    {
      "name": "nginx_mtail",
      "script": "/etc/alligator/mtail/nginx.mtail",
      "log_level_vm": "debug"
    }
  ]
}
```

### Delete

Delete uses the same shape, identified by `name`.

```
{
  "mtail": [
    {
      "name": "nginx_mtail"
    }
  ]
}
```

With HTTP `DELETE`, Alligator calls the internal mtail context deletion path.

## Notes and Behavior

- If a context with the same `name` already exists, it is replaced. Replacement starts a new VM state generation: old variable stores and their exported series are removed, and correlation state is not preserved.
- If script file cannot be read, context creation fails.
- If no usable compiled context is available for an mtail handler, parser status is marked as failed for that payload.
- Entrypoint-level `mtail` value is stored in parser context name and used for lookup.
- VM entry expiry (`del ... after`) uses monotonic processing time, not the wall clock, and is independent of exported metric TTL. Deleting or expiring a visible entry removes its Alligator series immediately and it is not re-exported by later full exports.
- `hidden ... limit N` maps stay bounded without creating per-key metric series. Lifecycle counters (`alligator_mtail_variables_*`) are labeled by `program`, `context`, and `variable` only and are removed with their context.

## Recommended Layout

For maintainability:

- store scripts in a dedicated directory (for example, `/etc/alligator/mtail/`)
- use stable context names (`service_parser`, `pipeline_parser`, etc.)
- keep one logical script per mtail context

## Configuration Examples

### Example 1: Aggregate file source with mtail script context

```
aggregate {
    mtail file:///var/log/maillog name=postfix log_level=info notify=only state=stream;
    mtail kafka://127.0.0.1:9092/maillog?group.id=alligator-mtail name=postfix;
}

mtail {
    name postfix;
    script /etc/alligator/mtail/postfix.mtail;
}
```

Use this when Alligator reads logs from a file (or a Kafka topic — [kafka_logs.md](../parsers/kafka_logs.md)) and parses them with an mtail program selected by `name=postfix`.

Kernel messages use `kmsg://` (not `file:///dev/kmsg`). See [kmsg.md](../kmsg.md) for the line format and a copy-pasteable lockup / hung-task / page-allocation mtail program.

### Example 2: Multiple scripts and dedicated ports

```
mtail {
    name nginx_access;
    script /etc/alligator/mtail/nginx_access.mtail;
}

mtail {
    name app_errors;
    script /etc/alligator/mtail/app_errors.mtail;
    log_level_vm debug;
}

entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail nginx_access;
    namespace web;
}

entrypoint {
    bind 0.0.0.0:19102;
    handler mtail;
    mtail app_errors;
    namespace app;
}
```

Use this pattern when each log stream has a different grammar and should be parsed by a separate mtail program.

### Example 3: Secure mtail ingestion endpoint

```
mtail {
    name secure_logs;
    script /etc/alligator/mtail/secure_logs.mtail;
}

entrypoint {
    bind 0.0.0.0:19443;
    handler mtail;
    mtail secure_logs;
    tls_certificate /etc/alligator/tls/server.crt;
    tls_key /etc/alligator/tls/server.key;
    tls_ca /etc/alligator/tls/ca.crt;
    allow 10.10.0.0/16;
    deny 0.0.0.0/0;
}
```

Use this for production ingest where only trusted clients should be able to send logs.

### Example 4: Dynamic API registration and entrypoint update

Create/update mtail contexts:

```
POST /api/v1/config
Content-Type: application/json

{
  "mtail": [
    {
      "name": "nginx_access",
      "script": "/etc/alligator/mtail/nginx_access.mtail"
    },
    {
      "name": "app_errors",
      "script": "/etc/alligator/mtail/app_errors.mtail",
      "log_level_vm": "debug"
    }
  ]
}
```

Configure entrypoints that reference them:

```
POST /api/v1/config
Content-Type: application/json

{
  "entrypoint": [
    {
      "bind": "0.0.0.0:19101",
      "handler": "mtail",
      "mtail": "nginx_access",
      "namespace": "web"
    },
    {
      "bind": "0.0.0.0:19102",
      "handler": "mtail",
      "mtail": "app_errors",
      "namespace": "app"
    }
  ]
}
```
