**Language / Язык:** [English](supervisor.md) | [Русский](../ru/parsers/supervisor.md)

## Supervisor

Collects Supervisor process state over XML-RPC and/or process lifecycle events from the main `supervisord` log.

Handler name is **`supervisor`**. One handler handles both modes, chosen by URL/transport: `http(s)://` (including `http://unix:...`) scrapes the XML-RPC API, `file://` tails the log via filetailer.

### Connection URL

XML-RPC examples:

```
supervisor http://user:pass@host:9001/RPC2 name=web;
supervisor http://unix:/var/run/supervisor.sock:/RPC2 name=local;
```

Default path is `/RPC2` when the URL has no path.

Log tailing example:

```
supervisor file:///var/log/supervisor/supervisord.log name=local state=save;
```

`state=save` persists only the file offset; parser counters reset on Alligator restart. Log rotation is handled by the filetailer, but events emitted while the file is rotated or truncated may be missed. Use `name=` / `add_labels` to identify instances.

### XML-RPC request

Alligator sends one XML-RPC `system.multicall` POST calling:

- `supervisor.getAllProcessInfo`
- `supervisor.getState`
- `supervisor.getPID`
- `supervisor.getAPIVersion`
- `supervisor.getSupervisorVersion`
- `supervisor.getIdentification`

Faults are handled per item in the multicall response; one failed call does not discard the other results.

### Example

```
aggregate {
    supervisor http://user:pass@host:9001/RPC2 name=web;
    supervisor http://unix:/var/run/supervisor.sock:/RPC2 name=local;
    supervisor file:///var/log/supervisor/supervisord.log name=local state=save;
}
```

### Metrics from XML-RPC

Instance-level:

- `supervisor_up` — 1 if the scrape succeeded, 0 otherwise
- `supervisor_state_code` — 2=FATAL, 1=RUNNING, 0=RESTARTING, -1=SHUTDOWN
- `supervisor_pid`
- `supervisor_info{version,api_version,identifier}` — 1
- `supervisor_processes_total`
- `supervisor_processes{state="..."}` — counts for `STOPPED`, `STARTING`, `RUNNING`, `BACKOFF`, `STOPPING`, `EXITED`, `FATAL`, `UNKNOWN`
- `supervisor_group_processes{group,state}` — process count per group and state

Per process (`group`, `process`):

- `supervisor_process_state` — numeric state code
- `supervisor_process_running` — 1/0
- `supervisor_process_start_time_seconds`
- `supervisor_process_last_stop_time_seconds`
- `supervisor_process_uptime_seconds`
- `supervisor_process_last_stop_age_seconds`
- `supervisor_process_pid`
- `supervisor_process_exit_status`
- `supervisor_process_spawn_error` — 1/0

### Metrics from log

Labels only include `process`; the instance is identified via `name=` / `add_labels`:

- `supervisor_process_starts_total`
- `supervisor_process_restarts_total`
- `supervisor_process_exits_total`
- `supervisor_process_unexpected_exits_total`
- `supervisor_process_stops_total`
- `supervisor_process_stable_starts_total`
- `supervisor_process_gave_up_total`
- `supervisor_process_last_exit_status`

### Limitations

- The aggregate parser does not collect CPU, memory, file descriptors, threads, or PSS. Use the [system](../system.md) process collector or [cAdvisor](../system.md#cadvisor) for resource metrics; note container PID namespace caveats when matching Supervisor PIDs.
- The `group` label is not available from the main `supervisord` log; log metrics carry process names only.
- Log-derived counters reset on Alligator restart; `state=save` persists only the file offset.
- Use `name=` / `add_labels` to distinguish multiple Supervisor instances.
- XML-RPC `system.multicall` faults are isolated per item.
