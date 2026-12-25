**Language / Язык:** [English](../../parsers/supervisor.md) | [Русский](supervisor.md)

## Supervisor

Собирает состояние процессов Supervisor через XML-RPC и/или события жизненного цикла из основного лога `supervisord`.

Имя handler'а — **`supervisor`**. Один handler поддерживает оба режима, выбор по URL/транспорту: `http(s)://` (включая unix-сокет в форме `http://unix:...`) опрашивает XML-RPC API, `file://` читает лог через filetailer.

### Connection URL

Примеры XML-RPC:

```
supervisor http://user:pass@host:9001/RPC2 name=web;
supervisor http://unix:/var/run/supervisor.sock:/RPC2 name=local;
```

Путь по умолчанию — `/RPC2`, если в URL нет path.

Пример чтения лога:

```
supervisor file:///var/log/supervisor/supervisord.log name=local state=save;
```

`state=save` сохраняет только смещение в файле; счётчики парсера сбрасываются при перезапуске Alligator. Ротацию лога обрабатывает filetailer, но события, записанные во время ротации или усечения файла, могут быть потеряны. Для идентификации инстансов используйте `name=` / `add_labels`.

### XML-RPC запрос

Alligator делает один XML-RPC POST `system.multicall` с вызовами:

- `supervisor.getAllProcessInfo`
- `supervisor.getState`
- `supervisor.getPID`
- `supervisor.getAPIVersion`
- `supervisor.getSupervisorVersion`
- `supervisor.getIdentification`

Ошибки (faults) обрабатываются по каждому элементу multicall отдельно; ошибка одного вызова не отбрасывает остальные результаты.

### Пример

```
aggregate {
    supervisor http://user:pass@host:9001/RPC2 name=web;
    supervisor http://unix:/var/run/supervisor.sock:/RPC2 name=local;
    supervisor file:///var/log/supervisor/supervisord.log name=local state=save;
}
```

### Метрики из XML-RPC

Уровень инстанса:

- `supervisor_up` — 1, если scrape успешен, иначе 0
- `supervisor_state_code` — 2=FATAL, 1=RUNNING, 0=RESTARTING, -1=SHUTDOWN
- `supervisor_pid`
- `supervisor_info{version,api_version,identifier}` — 1
- `supervisor_processes_total`
- `supervisor_processes{state="..."}` — количество для `STOPPED`, `STARTING`, `RUNNING`, `BACKOFF`, `STOPPING`, `EXITED`, `FATAL`, `UNKNOWN`
- `supervisor_group_processes{group,state}` — число процессов в группе по состояниям

По процессу (`group`, `process`):

- `supervisor_process_state` — числовой код состояния
- `supervisor_process_running` — 1/0
- `supervisor_process_start_time_seconds`
- `supervisor_process_last_stop_time_seconds`
- `supervisor_process_uptime_seconds`
- `supervisor_process_last_stop_age_seconds`
- `supervisor_process_pid`
- `supervisor_process_exit_status`
- `supervisor_process_spawn_error` — 1/0

### Метрики из лога

Лейблы содержат только `process`; инстанс задаётся через `name=` / `add_labels`:

- `supervisor_process_starts_total`
- `supervisor_process_restarts_total`
- `supervisor_process_exits_total`
- `supervisor_process_unexpected_exits_total`
- `supervisor_process_stops_total`
- `supervisor_process_stable_starts_total`
- `supervisor_process_gave_up_total`
- `supervisor_process_last_exit_status`

### Ограничения

- Aggregate-парсер не собирает CPU, память, file descriptors, потоки и PSS. Для ресурсных метрик используйте process-коллектор [system](../system.md) или [cAdvisor](../system.md#cadvisor); учитывайте caveat с PID namespace контейнеров при сопоставлении PID Supervisor.
- Лейбл `group` недоступен из основного лога `supervisord`; метрики из лога содержат только имена процессов.
- Счётчики из лога сбрасываются при перезапуске Alligator; `state=save` сохраняет только смещение в файле.
- Для различения нескольких инстансов Supervisor используйте `name=` / `add_labels`.
- XML-RPC faults в `system.multicall` обрабатываются изолированно по элементам.
