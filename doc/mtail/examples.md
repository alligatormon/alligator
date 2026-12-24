# Mtail Examples

This page contains practical examples for using mtail in Alligator.

## 1) Basic Line Counter

Mtail script (`/etc/alligator/mtail/linecount.mtail`):

```
counter lines_total

/$/ {
  lines_total++
}
```

Alligator config:

```
mtail {
    name linecount;
    script /etc/alligator/mtail/linecount.mtail;
}

entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail linecount;
}
```

Every ingested line increments `lines_total`.

## 2) Histogram by HTTP Code

Mtail script (`/etc/alligator/mtail/latency.mtail`):

```
histogram webserver_latency_by_code by code buckets 0, 1, 2, 4, 8

/latency=(?P<latency>\d+)s httpcode=(?P<httpcode>\d+)/ {
    webserver_latency_by_code [$httpcode] = $latency
}
```

Expected metric families:

- `webserver_latency_by_code_bucket{le="..."}`
- `webserver_latency_by_code_sum`
- `webserver_latency_by_code_count`

## 3) Multiple Mtail Programs

You can register multiple contexts and bind them per entrypoint.

```
mtail {
    name nginx_access;
    script /etc/alligator/mtail/nginx_access.mtail;
}

mtail {
    name app_errors;
    script /etc/alligator/mtail/app_errors.mtail;
}

entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail nginx_access;
}

entrypoint {
    bind 0.0.0.0:19102;
    handler mtail;
    mtail app_errors;
}
```

## 4) Dynamic API Push

Register mtail context at runtime:

```
POST /api/v1/config
Content-Type: application/json

{
  "mtail": [
    {
      "name": "linecount",
      "script": "/etc/alligator/mtail/linecount.mtail"
    }
  ]
}
```

Delete context:

```
DELETE /api/v1/config
Content-Type: application/json

{
  "mtail": [
    { "name": "linecount" }
  ]
}
```

## 5) Debugging Tips

- Set mtail stage logs (`log_level_vm`, `log_level_parser`, etc.) in `mtail {}`.
- Set `log_level debug` on the `entrypoint {}` to inspect runtime behavior.
- If metrics are missing, verify:
  - script path exists and is readable by Alligator
  - `entrypoint.handler` is `mtail`
  - `entrypoint.mtail` references an existing mtail context name

## 6) Input Shape Expectations

The mtail handler processes text streams line by line (`\n` separated):

- complete lines are executed immediately
- partial trailing line is buffered
- buffered tail is prepended to the next incoming chunk

This behavior is important for TCP/HTTP chunked log delivery where records can split across packets.

## 7) `zip()` over `split()` arrays (amtail extension)

`zip` walks several named `split()` arrays in lockstep (shortest wins; arity ≤ 8):

```
gauge upstream_rt by server
counter upstream_st by server

/(?P<rt>[^ ]+) (?P<st>[^ ]+) (?P<sv>[^ ]+)/ {
  $responses = split(",", $rt)
  $statuses = split(",", $st)
  $servers = split(",", $sv)
  zip($servers, $responses, $statuses) as ($server, $rtv, $stv) {
    upstream_rt[$server] = $rtv
    upstream_st[$server] = $stv
  }
}
```

Empty source → `split` count `0` → `zip` body does not run. For a single array use `range($arr) as $x { }`.

Nginx JSON access logs (retries on `","`, fallback / second group on `" : "`): see amtail examples

- [`examples/zip_basic.mtail`](https://github.com/alligatormon/amtail/blob/main/examples/zip_basic.mtail)
- [`examples/nginx_json_upstream.mtail`](https://github.com/alligatormon/amtail/blob/main/examples/nginx_json_upstream.mtail)
- overview: [`examples/README.md`](https://github.com/alligatormon/amtail/blob/main/examples/README.md)

(Also under `src/external/amtail/examples/` in this repo.)

## 8) Postfix-style `queue_id` Correlation (Hidden Maps, `del`, `del ... after`, `limit`)

Correlate Postfix queue records with campaign metadata without exporting `queue_id` as a metric label. Both correlation maps are `hidden`, so no per-queue metric series are created.

Mtail script (`/etc/alligator/mtail/postfix_correlation.mtail`):

```
hidden text campaign_id_by_queue by queue_id limit 100000
hidden text campaign_run_by_queue by queue_id limit 100000

counter campaign_started by campaign_id, campaign_run
counter campaign_delivered by campaign_id, campaign_run

/^queued (?P<queue_id>\w+) (?P<campaign_id>\w+) (?P<campaign_run>\w+)$/ {
  campaign_id_by_queue[$queue_id] = $campaign_id
  campaign_run_by_queue[$queue_id] = $campaign_run
  campaign_started[$campaign_id, $campaign_run]++
  del campaign_id_by_queue[$queue_id] after 48h
  del campaign_run_by_queue[$queue_id] after 48h
}

/^delivered (?P<queue_id>\w+)$/ {
  $cid = campaign_id_by_queue[$queue_id]
  $crun = campaign_run_by_queue[$queue_id]
  if ($cid != "" && $crun != "") {
    campaign_delivered[$cid, $crun]++
  }
  del campaign_id_by_queue[$queue_id]
  del campaign_run_by_queue[$queue_id]
}
```

Lifecycle behavior:

- Normal completion: the `delivered` line reads the hidden values and immediately `del`s both entries.
- Lost completion: `del ... after 48h` expires entries 48 hours after their last write (monotonic processing time). Scheduling expiry does not count as a write, and reads do not extend TTL.
- Unexpected cardinality: `limit 100000` synchronously evicts the least-recently-used entry when a new `queue_id` would exceed the limit.
- Missing/expired reads return the empty string and do not allocate or evict anything.
- `campaign_started` / `campaign_delivered` export only `campaign_id` and `campaign_run` labels; `queue_id` never appears as a label.
- Lifecycle counters `alligator_mtail_variables_entries`, `alligator_mtail_variables_deleted_total`, `alligator_mtail_variables_expired_total`, and `alligator_mtail_variables_evicted_total` are labeled by `program`, `context`, and `variable` for observability without per-queue cardinality.
- Reloading the `mtail` context clears correlation state and exported series from the previous generation.

See also the bundled example: `src/external/amtail/examples/postfix_correlation.mtail`.

## 9) Upstream Google mtail Script Examples

For ready-to-use mtail programs, see the official examples directory:

- https://github.com/google/mtail/tree/main/examples

Useful starter scripts:

- postfix: https://github.com/google/mtail/blob/main/examples/postfix.mtail
- linecount: https://github.com/google/mtail/blob/main/examples/linecount.mtail
- histogram: https://github.com/google/mtail/blob/main/examples/histogram.mtail
- mysql slow queries: https://github.com/google/mtail/blob/main/examples/mysql_slowqueries.mtail
- apache combined: https://github.com/google/mtail/blob/main/examples/apache_combined.mtail

Recommended workflow:

1. Copy one script into `/etc/alligator/mtail/`.
2. Adapt regexes and metric names to your log format.
3. Register it in Alligator via `mtail { name ...; script ...; }`.
