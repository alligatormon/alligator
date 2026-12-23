**Language / Язык:** [English](../configuration.md) | [Русский](configuration.md)

# Конфигурация

## Индекс документации

| Тема | Документ |
|-------|----------|
| Сбор метрик (pull) | [aggregate.md](aggregate.md) |
| Приём метрик (push) и scrape | [entrypoint.md](entrypoint.md) |
| Метрики хоста | [system.md](system.md) |
| eBPF collectors (метрики, не continuous profiler) | [bpf.md](bpf.md) — [возможности](bpf.md#возможности-и-чем-это-не-является) |
| PromQL / SQL запросы | [query.md](query.md) |
| Экспорт и автоматизация | [action.md](action.md), [scheduler.md](scheduler.md) |
| Пространства имён метрик | [namespace.md](namespace.md) |
| Разбор логов | [grok.md](grok.md), [mtail/README.md](mtail/README.md) |
| VRL (avrl) remap / metrics / DNS builtins | [vrl/README.md](vrl/README.md) |
| Пользовательские модули | [lang.md](lang.md) |
| Проверки DNS resolution | [resolver.md](resolver.md) |
| Мониторинг TLS-сертификатов | [x509.md](x509.md) |
| Репликация кластера | [cluster.md](cluster.md) |
| Service discovery | [service-discovery.md](service-discovery.md) |
| HTTP API | [api.md](api.md) |
| Blackbox walkthrough (по запросу и по расписанию) | [blackbox.md](blackbox.md) |
| Blackbox probe modules | [probe.md](probe.md) |
| Puppeteer / browser checks | [puppeteer.md](puppeteer.md), [chromecdp.md](chromecdp.md) |
| Kubernetes operator | [kubernetes-operator.md](kubernetes-operator.md) |
| Thread pools | [threaded-loop.md](threaded-loop.md) |
| Логирование для разработчиков (`glog` / `carglog`) | [logging.md](logging.md) |

### Контексты конфигурации верхнего уровня

Эти блоки могут появляться в `/etc/alligator.conf` (plain) или JSON-конфигурации:

| Контекст | Назначение |
|---------|---------|
| `entrypoint` | Адреса прослушивания, handlers, scrape/export endpoints |
| `aggregate` | Poll внешних targets и запуск parsers |
| `system` | Сбор метрик хоста и контейнеров |
| `bpf` | eBPF kprobe/uprobe и built-in probes как Prometheus-метрики (не flamegraphs); см. [bpf.md](../bpf.md) |
| `query` | PromQL или SQL по расписанию |
| `action` | Экспорт метрик или запуск команд |
| `scheduler` | Trigger actions по интервалу |
| `resolver` | DNS servers для blackbox/resolver checks |
| `namespace` | Объявление префиксов metric namespace |
| `grok` | Регистрация grok pattern sets |
| `mtail` | Регистрация mtail programs |
| `vrl` | Регистрация avrl programs (`dns_lookup` / `reverse_dns`, negative DNS cache) |
| `otlp_traces` | Политика OTLP `/v1/traces`: forward, RED-метрики, логи ошибок; см. [metric-receive.md](metric-receive.md) |
| `lang` | Загрузка external language modules |
| `probe` | Prometheus-style probe modules (`GET /probe`); см. [probe.md](probe.md) |
| `x509` | Мониторинг certificate files |
| `cluster` / `instance` | Cluster membership |
| `puppeteer` | Headless browser automation (Node.js Puppeteer) |
| `chromecdp` | Метрики браузера через Chrome DevTools Protocol (без Node.js) |
| `threaded_loop` | Именованные worker thread pools |
| `enrichment_table` | Таблицы CSV / MaxMind для VRL; см. [vrl/README.md](vrl/README.md) |
| `persistence` | Сохранение метрик на диск между перезапусками |
| `modules` | Сопоставление имён и путей `.so` для parsers и `lang so` |

### Глобальные директивы

Задаются вне контекстных блоков (plain) или как ключи верхнего уровня JSON:

| Директива | Назначение |
|-----------|------------|
| `log_level`, `log_dest`, `log_channel`, `log_form`, `log_time`, `log_time_format` | Логирование по умолчанию и именованные каналы |
| `ttl` | Глобальный TTL метрик (секунды) |
| `percentile_buffer_min` | Нижняя граница размера кольца для quantiles (по умолчанию 0). Позволяет оставить label `0.9` при `quantiles 0.9`, но выделить например 1000 слотов; не уменьшает более точные размеры (`0.9000` → 10000). Также принимается в `mapping` (не задано → этот global) |
| `percentile_calc_every` | Heapsort не чаще чем раз в N вставок в percentile buffer (0/не задано = на каждую вставку). Перед сортировкой collect-кольцо копируется в sort-буфер. Также принимается в `mapping` (не задано → этот global). Не применяется, если задан `quantile_window` |
| `quantile_window` | Скользящее окно в секундах для quantiles в mapping (0 = кольцо по числу сэмплов). Также принимается в `mapping` (не задано → этот global). Фактическое окно — `min(окно, размер_кольца / частота_вставок)`. Вставки пересчитывают квантиль не чаще раза в секунду, остальное обновляет expire sweep |
| `quantile_window_empty` | `delete` (по умолчанию) или `zero`, если в окне нет сэмплов. `delete` удаляет серии `*_quantile` на ближайшем expire sweep; `zero` продолжает отдавать 0. Также принимается в `mapping`. Неизвестное значение — предупреждение и `delete` |
| `aggregate_period` | Интервал scrape для `aggregate` |
| `system_collect_period` | Интервал сбора метрик хоста |
| `tls_collect_period` | Интервал файлового коллектора `x509` |
| `query_period` | Интервал внутренних query |
| `synchronization_period` | Интервал синхронизации кластера |
| `workers` | Размер thread pool libuv (`auto` или число) |
| `metrictree_hashfunc` | Хеш дерева метрик: `lookup3`, `murmur`, `crc32`, `XXH3` |
| `process_shell` | Shell для process spawner (по умолчанию `/bin/sh`) |
| `url_scheme_allow` | Схемы, которые может использовать удалённый источник конфигурации. Локальный файл и env применяются как написаны. [Подробнее](#url_scheme_allow). |
| `persistence` | `{ directory, period, promql }` — каталог, интервал сохранения метрик и необязательные PromQL-селекторы |

`promql` — массив PromQL instant selectors (`"promql": ["metric_name{label=\"x\"}", "other_metric"]`). В plain-конфиге `promql` повторяется внутри блока `persistence`. Селектор может быть голым именем (`other_metric`), строкой в кавычках или без кавычек со скобками (`node_cpu_seconds_total{mode="idle"}`). Нет поля или пустой массив — в `metric_dump` пишутся все серии. Серия пишется, если совпала хотя бы с одним селектором. Неверные селекторы пропускаются; если неверны все, не пишется ничего.

Синтаксис интервалов — в разделе [единицы времени](#available-units-for-time-data-in-configuration-file).

## url_scheme_allow

Общий для процесса список схем URL, которые может использовать **удалённый** источник конфигурации. Файл конфигурации и переменные окружения применяются как написаны. Только они меняют список: тот же ключ в теле HTTP API и в JSON из etcd, Consul или Kubernetes-scrape игнорируется и пишется в лог (`url_scheme_allow ignored from remote/API source`).

Директива **заменяет** встроенный список. Чтобы оставить умолчания и добавить схему, перечислите все имена по умолчанию и допишите новое.

```
url_scheme_allow http https tcp tls udp dtls icmp kmsg fastcgi postgresql mysql cassandra zookeeper resolver ws wss kafka grpc jmx;
```

```json
"url_scheme_allow": ["http", "https", "tcp", "unix"]
```

Сравнение без учёта регистра (`EXEC` и `exec` — одна запись). JSON-строка — одна схема, JSON-массив — весь список. Токен может быть голым именем (`http`) или URL (`http://…`); сохраняется только схема. Значение, которое не массив и не строка, оставляет текущий список. Пустой массив не разрешает ни одной схемы.

### По умолчанию

| Включено | Выключено |
|----------|-----------|
| `http` `https` | `exec` |
| `tcp` `tls` `udp` `dtls` `icmp` | `file` |
| `kmsg` `fastcgi` | `unix` |
| `postgresql` `mysql` `cassandra` `zookeeper` | `unixgram` |
| `resolver` `ws` `wss` `kafka` `grpc` `jmx` | |

`grpcs` — отдельная схема, не `grpc`, и остаётся выключенной, пока её не перечислят.

### Где проверяется URL

| Источник | Что проверяется |
|----------|-----------------|
| HTTP API (`/api/v1/`) | `url` в `aggregate`; `expr` в `action`, если в нём есть `://`; `docker` в `system.cadvisor` |
| Конфигурация Consul и etcd | JSON-документ по тем же правилам, что и HTTP API |
| Consul discovery | `alligator_url` либо URL вида `{alligator_proto}://{host}:{port}{path}` |
| Аннотации pod в Kubernetes | scrape URL, который собирает alligator: `{proto}://{podIP}:{containerPort}{path}` |
| `GET /probe` | URL, который probe-модуль собирает из своей схемы и аргумента `target` |

Отклонённый URL пишется в лог и пропускается. Тело ответа API — `url scheme not allowed`. В логе ищите `not in url_scheme_allow` или `url scheme not allowed`.

С удалённого источника до проверки URL отбрасываются ключи: `url_scheme_allow`, `modules`, `probe`, `lang`, `puppeteer`, `chromecdp` и подмена путей `system` — `sysfs`, `procfs`, `rundir`, `usrdir`, `etcdir`. Описание probe-**модуля** поэтому лежит в локальном файле; последующий `GET /probe` всё равно сверяет target URL с этим списком.

### Unix-сокеты

Сначала проверяется схема перед `://`. Если authority — Unix-сокет, в списке дополнительно нужны `unix` или `unixgram`. `http://unix:/var/run/docker.sock:…` разрешён, когда в списке есть и `http`, и `unix`.

| URL | В списке должны быть |
|-----|----------------------|
| `http://127.0.0.1/metrics` | `http` |
| `exec:///bin/true` | `exec` |
| `file:///etc/passwd` | `file` |
| `unix:///var/run/docker.sock` | `unix` |
| `unixgram:///tmp/chrony.sock` | `unixgram` |
| `http://unix:/var/run/docker.sock:/containers/json` | `http` и `unix` |
| `https://unix:/var/run/docker.sock:…` | `https` и `unix` |
| `tcp://unix:/var/run/app.sock` | `tcp` и `unix` |
| `tls://unix:/var/run/app.sock` | `tls` и `unix` |
| `udp://unix:/var/run/app.sock` | `udp` и `unix` |
| `dtls://unix:/var/run/app.sock` | `dtls` и `unix` |
| `fastcgi://unix:/run/php.sock` | `fastcgi` и `unix` |

`scheme://unixgram:…` требует эту схему и `unixgram`.

URL сокета cadvisor по умолчанию — `http://unix:/var/run/docker.sock:/containers/json`. В локальном файле он работает со встроенным списком. Тот же объект из API, etcd или Consul отклоняется, пока в локальном списке не окажутся и `http`, и `unix`.

### Редиректы

Абсолютный `Location` на 301, 302, 307 и 308 проверяется отдельно. Принимаются только `http://` и `https://`. Транспорт `://unix:` или `://unixgram:` в таком `Location` отклоняется, в том числе когда `unix` есть в этом списке. Относительный `Location` (`/path`) остаётся на текущем хосте.

### Аннотации Kubernetes

Аннотация pod — не произвольный URL. Alligator собирает `{proto}://{podIP}:{containerPort}{path}` и сверяет эту строку со списком.

| Аннотация | Правило |
|-----------|---------|
| `alligator/<port>-proto` | `http` или `https`. `exec` отклоняется сразу при чтении аннотации. Значение с `:` или `://` отклоняется. |
| `alligator/<port>-path` | Пусто либо путь с `/` в начале и без `@`. Хост остаётся IP pod. |
| `alligator/<port>-handler` | Любой parser, кроме `kubernetes_endpoint`, `kubernetes_ingress` и `kubernetes_operator` (они подставляют API-токен). |

Со списком по умолчанию проходят `http` и `https`. См. [kubernetes-operator.md](kubernetes-operator.md). В Helm chart `config.entrypoint.api` выключен, поэтому из кластера этот список недоступен, пока chart не изменят.

### Docker-сокет из удалённого источника

Укажите `unix` в локальном файле вместе со всеми схемами, которые должны остаться разрешены:

```
url_scheme_allow http https tcp tls udp dtls icmp kmsg fastcgi postgresql mysql cassandra zookeeper resolver ws wss kafka grpc jmx unix;
```

После этого удалённый документ может задать:

```json
{
  "system": {
    "cadvisor": {
      "docker": "http://unix:/var/run/docker.sock:/containers/json"
    }
  }
}
```

Если убрать из этой строки `http`, пропадёт и `http`: директива заменяет список по умолчанию.

## Доступные уровни логирования
- off
- fatal
- error
- warn
- info
- debug
- trace

## Назначения логов
```
log_dest <dest>;
```

Назначение может быть standard streams Unix ОС, файл, UDP-порт или TCP socket. Например, директива может быть задана так:
```
- stdout
- stderr
- file:///var/log/messages
- udp://127.0.0.1:514
- tcp://127.0.0.1:1514
- http://127.0.0.1:9200/alligator-logs/_bulk
- kafka://127.0.0.1:9092/alligator-logs
```

Kafka destinations (`kafka://brokers/topic`) публикуют логи асинхронно через `librdkafka`. Используйте их только на именованных записях `log_channel`; глобальный default channel `log_dest` не меняется, пока вы явно его не настроите.

Формат broker list: `host:port` или comma-separated `host1:port1,host2:port2`. Имя topic — URI path.
Можно задать optional `kafka_key` и `kafka_options` per channel или передать options в URI query parameters.

Kafka channels non-blocking. Если internal producer queue полон или broker недоступен, log lines drop-ятся и throttled diagnostic пишется в stderr.

### Метрики log channel shipper

Alligator экспортирует counters (via `system_carg`) для каждой записи log channel:

| Metric | Labels | Значение |
|--------|--------|---------|
| `alligator_log_channel_sent_total` | `channel`, `kind` | accepted by sink (queued/written) |
| `alligator_log_channel_dropped_total` | `channel`, `kind`, `reason` | intentionally dropped |
| `alligator_log_channel_errors_total` | `channel`, `kind`, `reason` | produce/serialize failure |
| `alligator_log_channel_buffer_bytes` | `channel`, `tier` | bytes в send spool (`memory` или `disk`) |

`kind`: `raw` (`log_channel_raw`), `out` (transformed `log_channel_out`), `diag` (`carglog` / `glog`).

Примеры `reason`: `queue_full`, `disconnected`, `busy`, `buffer_full`, `too_large`, `produce`, `serialize`, `oom`.

```promql
rate(alligator_log_channel_dropped_total{kind="out"}[5m])
  /
clamp_min(
  rate(alligator_log_channel_sent_total{kind="out"}[5m])
  + rate(alligator_log_channel_dropped_total{kind="out"}[5m]),
  1e-9)
```

### TCP/HTTP send buffer (`buffer_*`)

TCP и HTTP log destinations используют per-channel временный send spool: multithreaded entrypoints могут enqueue готовые lines без блокировки на socket. Producers только копируют в memory window под mutex. Disk I/O и socket writes — на send path.

| Option | Default | Meaning |
|--------|---------|---------|
| `buffer_memory` | `8MB` | In-memory window. `0` отключает spool и оставляет legacy one-slot `busy` / `disconnected` drops. |
| `buffer_disk` | unset | Directory для spill-файла `{dir}/{channel}.spool`. Без него — только memory. |
| `buffer_disk_size` | `256MB` | Cap для spill + on-disk bytes при `buffer_disk`. |
| `buffer_threads` | `1` | Размер disk worker pool (process max по channels) и глубина TCP in-flight write pipeline (`auto` = CPU count, hard cap 16). HTTP по-прежнему шлёт один request за раз. |

Sizes — integer bytes или суффикс `K`/`M`/`G` (1024). Пока в памяти есть место и нет backlog на диске, записи остаются в RAM; иначе — in-memory spill и фоновый worker пишет spill в файл. При заполнении памяти ниже половины cap worker подгружает с диска. Drop `buffer_full` только когда заполнены все enabled tiers; record больше обоих caps — `too_large`.

Пока live TCP/HTTP sink reconnect-ится, lines остаются в spool (`sent`). `disconnected` — только для missing/closing sink. Spool file без `fsync` на record; resume при следующем open того же channel name, unlink при free channel.

```
log_channel {
    name es;
    dest http://127.0.0.1:9200/alligator-logs/_bulk;
    buffer_memory 8MB;
    buffer_disk /var/lib/alligator/logspool;
    buffer_disk_size 256MB;
    buffer_threads 2;
}
```

TCP log destinations подключаются асинхронно через libuv. С `buffer_memory 0`, если remote side не connected или write in progress, log lines drop-ятся (`reason=disconnected|busy`). Reconnection retry в background каждые несколько секунд.

Когда и URI query parameters, и `kafka_options` присутствуют, значения `kafka_options` имеют приоритет.

Рекомендуемые formats для Kafka consumers: `log_format json` или `log_format elastic`.

```json
{
  "log_channel": [
    {
      "name": "kafka-aggregate",
      "dest": "kafka://127.0.0.1:9092/alligator-aggregate-logs?key=aggregate",
      "kafka_options": {
        "acks": "all",
        "compression.type": "lz4",
        "linger.ms": 20
      },
      "log_format": "json",
      "log_time": true
    }
  ],
  "aggregate": [
    {
      "url": "tcp://127.0.0.1:9100",
      "handler": "prometheus",
      "log_channel": "kafka-aggregate"
    }
  ]
}
```

TCP log destinations подключаются асинхронно через libuv. Если remote side не connected или write in progress, log lines drop-ятся. Reconnection retry в background каждые несколько секунд.

HTTP destinations (`http://host:port/path` или `https://host:port/path`) POST logs в Elasticsearch-compatible endpoints через bulk NDJSON protocol (`Content-Type: application/x-ndjson`). HTTP(S) channels по умолчанию `log_format elastic`. Bulk actions используют `create` (не `index`), чтобы OpenSearch/ES **data streams** принимали запись; обычные индексы без явного `_id` работают так же.

Опциональный **клиентский TLS** для `https://` log destinations (Elasticsearch/OpenSearch mTLS). Пути — PEM-файлы. Для `http://` эти поля игнорируются.

- `tls_certificate` / `tls_key` — клиентский сертификат и ключ (mTLS). Нужны оба. Сертификат без ключа, ключ без сертификата или пустой путь пишется в лог при разборе конфигурации, и channel не устанавливается. Предыдущий channel с тем же именем остаётся.
- `tls_ca` — опциональный CA bundle для проверки серверного сертификата. CA без клиентского сертификата допустим.
- `tls_verify` — `on` проверяет серверный сертификат. Для `https://` проверка по умолчанию **включена** (default CA paths OpenSSL, если `tls_ca` не задан). Наличие `tls_ca` без явного `tls_verify` также включает проверку. Явный `off` отключает проверку (не рекомендуется для production). Клиентский сертификат всё равно предъявляется, когда заданы оба файла, в том числе при выключенной проверке.

Для Logstash TCP inputs с JSON codec используйте `tcp://` с `log_format elastic` — каждая log line JSON document, terminated newline.

`log_format json` пишет один JSON object per line с `message`, `key` (из context `carg->key`) и `date` (channel timestamp). Работает с любым destination: stdout, file, UDP, TCP.

Optional per-channel fields для remote logging:

- `log_format` — `plain` (default для TCP/stdout/file), `json`, или `elastic` / `elasticsearch` / `ecs`
- `log_index` — Elasticsearch index name template, strftime-compatible (default `alligator-%Y.%m.%d`)
- `kafka_key` — partition key для Kafka destination
- `kafka_options` — object с `librdkafka` producer options (`name: value`)
  - JSON config: `"kafka_options": {"acks":"all","linger.ms":20}`
  - Plain config: повторите `kafka_options key:value;` внутри `log_channel { ... }`
- `tls_certificate` / `tls_key` / `tls_ca` / `tls_verify` — HTTPS client TLS (см. выше)

```json
{
  "log_channel": [
    {
      "name": "elk-http",
      "dest": "http://127.0.0.1:9200/alligator-logs/_bulk",
      "log_index": "alligator-%Y.%m.%d"
    },
    {
      "name": "elk-mtls",
      "dest": "https://es.example:9200/_bulk",
      "tls_certificate": "/etc/alligator/tls/client.crt",
      "tls_key": "/etc/alligator/tls/client.key",
      "tls_ca": "/etc/alligator/tls/ca.crt",
      "tls_verify": "on",
      "log_index": "alligator-%Y.%m.%d"
    },
    {
      "name": "logstash-tcp",
      "dest": "tcp://127.0.0.1:5044",
      "log_format": "elastic"
    },
    {
      "name": "json-file",
      "dest": "file:///var/log/alligator.json.log",
      "log_format": "json",
      "log_time": true
    }
  ]
}
```

## Log channels

Именованные log channels маршрутизируют context logs в разные destinations. Global `log_dest` остаётся default channel.

```json
{
  "log_dest": "stdout",
  "log_channel": [
    {"name": "aggregate", "dest": "file:///var/log/alligator-aggregate.log"},
    {"name": "system", "dest": "udp://127.0.0.1:514", "log_time": true}
  ],
  "aggregate": [
    {
      "url": "tcp://127.0.0.1:9100",
      "handler": "prometheus",
      "log_channel": "aggregate"
    }
  ]
}
```

Каждый channel принимает те же destination values, что `log_dest`. Optional per-channel fields: `log_form`, `log_time`, `log_time_format`.

Context logs через `carglog` prefixed `[context_key]` или `[channel_name/context_key]` при named channel.

### Raw stream passthrough (`log_channel_raw`)

На **entrypoint** и **aggregate** contexts, читающих user data из **files, kmsg или sockets** (`file://`, `kmsg://`, `tcp://`, `udp://`, `unix://`, `unixgram://`, `tls://`), `log_channel_raw` forwards incoming payload в named channel **line by line** (split на `\n`; trailing `\r` strip). Bytes без trailing newline buffer-ятся до next read. **Message body не переписывается** (без `carglog`-style `[channel/key]` prefix); channel settings только добавляют outer envelope:

- `log_format plain` + `log_time off` — каждая line отдельным write (payload без newline)
- `log_format plain` + `log_time on` — channel timestamp prefix, затем one line per write
- `log_format json` — один JSON object per line с `message` (payload), optional `key`, и `date`
- `log_format elastic` — ECS-style document per line с `@timestamp`, `message`, и metadata (HTTP destinations use bulk NDJSON)

Используйте как extra sink рядом с grok/mtail metric parsing или с `handler log` для log shipping без metrics.

`log_channel` (diagnostic logs via `carglog`) и `log_channel_raw` (incoming user payload) независимы.

**Multi-sink:** `log_channel_raw` и `log_channel_out` принимают одно или несколько имён channel.
JSON/YAML: строка или массив строк. Plain: значения через запятую и/или повторённые ключи.
Каждая готовая строка/событие пишется во все resolved sinks независимо (best-effort fan-out;
сбой одного не останавливает остальные). Неизвестные имена — warn и skip (без fallback на
default stdout). Diagnostic `log_channel` / `log_dest` остаются single-destination.

```conf
entrypoint {
    handler log;
    tcp 1514;
    log_channel_raw kafka-raw,file-raw;
}
```

```json
"log_channel_raw": ["kafka-raw", "file-raw"]
```

### Transformed log sink (`log_channel_out`)

После remap **VRL / grok / amtail** alligator может ship **transformed** events в
один или несколько named channels. Отдельно от `log_channel_raw` (passthrough input bytes).

| Option | Payload |
|--------|---------|
| `log_channel_raw` | original stream, physical lines |
| `log_channel_out` | remapped events (explicit operator per engine) |

**VRL (расширение Alligator, не Vector VRL):** только explicit `.log` / `.logs`.
Flat objects пишутся как flat JSON documents; strings — то же wrapping, что
`log_channel_write_raw`. Metrics via `.metrics` могут run на той же record.

```conf
log_channel {
    name pg-json;
    dest kafka://127.0.0.1:9092/pg-parsed;
    log_format json;
}

aggregate {
    vrl "file:///var/log/postgresql.csv" name=postgresql_csv
        log_channel_out=pg-json
        start_pattern='^\d{4}-\d{2}-\d{2}'
        condition_pattern='^\s'
        multiline_mode=continue_through;
}
```

Оба sink могут быть заданы сразу (raw audit + structured). В большинстве случаев предпочитайте один.

**amtail:** вызовите `emit_log("...")` или `emit_log($capture)` внутри script (расширение Alligator).
Без вызова → no log в `log_channel_out` (metrics всё ещё work).

**grok:** при successful match, если `log_channel_out` set, emit one flat JSON document
с named captures плюс `message` (matched line). Metrics unchanged, кроме `type none`:
документ уходит в канал, серии не создаются.

`handler log` поддерживает только passthrough через `log_channel_raw`. Для rewritten fields
нужен `handler grok` (или `mtail` / `vrl`) вместе с `log_channel_out`.

#### Пример: rewrite syslog headers и ship в OpenSearch / Elasticsearch

Приём RFC5424-style syslog по UDP, разбор PRI / timestamp / host / program / pid / message
и POST ECS-style bulk documents в OpenSearch-compatible `_bulk` endpoint.
HTTP Basic credentials можно указать в URL channel `dest` (`http://user:pass@host/...`).
Bulk actions используют `create` (совместимо с data streams и обычными индексами без `_id`).

Пример входной строки:

```text
<6>2026-09-09T19:03:15+03:00 app01.prod.example.com inventoryd[830815]: : stock sync failed sku=42
```

```conf
grok_patterns /etc/grok-patterns/patterns.conf;

grok {
    key app_syslog;
    name app_syslog;
    match '^<%{NONNEGINT:syslog_pri}>%{TIMESTAMP_ISO8601:syslog_ts} %{SYSLOGHOST:host} %{PROG:process_name}(?:\[%{POSINT:process_pid}\])?:\s*(?::\s*)?%{GREEDYDATA:message}$';
}

log_channel {
    name app-syslog-os;
    dest "http://writer:secret@logs.example.com:9200/app-logs/_bulk";
    log_format elastic;
    log_index "app-logs-%Y.%m";
}

entrypoint {
    handler grok;
    grok app_syslog;
    allow 127.0.0.1;
    udp 127.0.0.1:1514;
    log_channel_out app-syslog-os;
}
```

Эквивалент в JSON:

```json
{
  "grok_patterns": ["/etc/grok-patterns/patterns.conf"],
  "grok": [
    {
      "key": "app_syslog",
      "name": "app_syslog",
      "match": "^<%{NONNEGINT:syslog_pri}>%{TIMESTAMP_ISO8601:syslog_ts} %{SYSLOGHOST:host} %{PROG:process_name}(?:\\[%{POSINT:process_pid}\\])?:\\s*(?::\\s*)?%{GREEDYDATA:message}$"
    }
  ],
  "log_channel": [
    {
      "name": "app-syslog-os",
      "dest": "http://writer:secret@logs.example.com:9200/app-logs/_bulk",
      "log_format": "elastic",
      "log_index": "app-logs-%Y.%m"
    }
  ],
  "entrypoint": [
    {
      "handler": "grok",
      "grok": "app_syslog",
      "allow": ["127.0.0.1"],
      "udp": ["127.0.0.1:1514"],
      "log_channel_out": "app-syslog-os"
    }
  ]
}
```

При match отправляется document с captures (`syslog_pri`, `syslog_ts`, `host`,
`process_name`, `process_pid`, `message`) плюс `@timestamp` / metadata из
`log_format elastic`.

Проверка:

```bash
printf '%s\n' '<6>2026-09-09T19:03:15+03:00 app01.prod.example.com inventoryd[830815]: : stock sync failed sku=42' \
  | nc -u -w1 127.0.0.1 1514
curl -s localhost:1111/conf | jq '.log_channel, (.entrypoint[] | select(.key|test("1514")))'
curl -s localhost:1111/metrics | grep 'alligator_log_channel_.*kind="out"'
```

`alligator_log_channel_sent_total{kind="out",channel="app-syslog-os"}` должен расти.
Если остаётся ноль — grok `match` не попал в строку (raw passthrough всё ещё работает
с `handler log` + `log_channel_raw`, но без извлечения полей).

```json
{
  "log_channel": [
    {
      "name": "kafka-raw",
      "dest": "kafka://127.0.0.1:9092/alligator-raw-logs",
      "kafka_key": "syslog",
      "log_format": "json",
      "log_time": true
    }
  ],
  "entrypoint": [
    {
      "handler": "log",
      "tcp": "1514",
      "log_channel_raw": "kafka-raw"
    }
  ],
  "aggregate": [
    {
      "url": "file:///var/log/app.log",
      "handler": "log",
      "log_channel_raw": "kafka-raw"
    }
  ]
}
```

Plain config (log-only forwarding):

```conf
entrypoint {
    handler log;
    tcp 1514;
    log_channel_raw kafka-raw;
}

aggregate {
    log "file:///var/log/app.log" log_channel_raw=kafka-raw;
}
```

С metrics parsing (grok/mtail) на том же stream:

```json
  "entrypoint": [
    {
      "handler": "grok",
      "grok": "syslog",
      "tcp": "1514",
      "log_channel_raw": "kafka-raw"
    }
  ],
  "aggregate": [
    {
      "url": "file:///var/log/app.log",
      "handler": "mtail",
      "mtail": "app.mtail",
      "log_channel_raw": "kafka-raw"
    }
  ]
```

Plain:

```conf
entrypoint {
    handler grok;
    grok syslog;
    tcp 1514;
    log_channel_raw kafka-raw;
}

aggregate {
    mtail "file:///var/log/app.log" handler=mtail mtail=app.mtail log_channel_raw=kafka-raw;
}
```

На aggregate URL lines используйте `log_channel_raw=name`; внутри `entrypoint` blocks — `log_channel_raw name;`.

### Plain configuration: per-context log files

Определите один channel per context, каждый пишет в свой file под `/var/log/`, затем reference channel из того context:

```conf
# Global fallback log (startup, config parser, uncategorized messages)
log_level info;
log_dest file:///var/log/alligator.log;
log_time on;

# Channel definitions (one file per area)
log_channel {
    name aggregate;
    dest file:///var/log/alligator-aggregate.log;
    log_time on;
}

log_channel {
    name system;
    dest file:///var/log/alligator-system.log;
    log_time on;
}

log_channel {
    name entrypoint;
    dest file:///var/log/alligator-entrypoint.log;
    log_time on;
}

log_channel {
    name action;
    dest file:///var/log/alligator-action.log;
    log_time on;
}

log_channel {
    name remote-tcp;
    dest tcp://127.0.0.1:1514;
    log_time on;
}

log_channel {
    name elk;
    dest http://127.0.0.1:9200/alligator-logs/_bulk;
    log_index alligator-%Y.%m.%d;
    log_time on;
}

log_channel {
    name elk-mtls;
    dest https://es.example:9200/_bulk;
    tls_certificate /etc/alligator/tls/client.crt;
    tls_key /etc/alligator/tls/client.key;
    tls_ca /etc/alligator/tls/ca.crt;
    tls_verify on;
    log_index alligator-%Y.%m.%d;
    log_time on;
}

log_channel {
    name json-log;
    dest file:///var/log/alligator.json.log;
    log_format json;
    log_time on;
}

log_channel {
    name kafka-aggregate;
    dest kafka://127.0.0.1:9092/alligator-aggregate-logs;
    kafka_key aggregate;
    kafka_options acks:all;
    kafka_options compression.type:lz4;
    kafka_options linger.ms:20;
    log_format json;
    log_time on;
}

# --- contexts: pick channel + verbosity ---

system {
    base;
    network;
    log_level debug;
    log_channel system;
}

entrypoint {
    log_level debug;
    log_channel entrypoint;
    tcp 9100;
    handler prometheus;
}

aggregate {
    prometheus "http://127.0.0.1:9100/metrics" log_level=debug log_channel=aggregate;
    redis "tcp://localhost:6379" log_level=info log_channel=aggregate;
}

action {
    name export-metrics;
    serializer prometheus;
    expr http://127.0.0.1:9100/metrics;
    log_level trace;
    log_channel action;
}
```

`dest` и `log_dest` equivalent внутри `log_channel` block. На aggregate URL lines — `log_channel=name` и `log_channel_raw=name`; внутри `system`, `entrypoint`, `action` blocks — `log_channel name;` и `log_channel_raw name;`.

Query и другие contexts, логирующие via global `glog()`, всё ещё используют `log_dest` (default channel).

## Доступные единицы времени в файле конфигурации:
- `ms` — миллисекунды
- `s` — секунды (голое число в строке тоже секунды)
- `m` — минуты
- `h` — часы
- `d` — дни
- `w` — недели

Примеры: `timeout 5s;`, `period 1m;`, `dns_timeout 2s;`, `"ttl": "1h"`.
JSON integers для millisecond fields — raw milliseconds (`2000` == `"2000ms"`).
См. также [vrl/README.md](vrl/README.md) для VRL DNS duration options.
## Комментарии в plain config
Plain configuration parser поддерживает single-line и multiline comments:
- `# comment text` для single-line comments.
- `/* comment text */` для multiline comments.


## /etc/alligator.conf
Ниже пример структуры configuration file для Alligator:
```
log_level <level>;
ttl <time>;

entrypoint {
    <options>;
}

resolver {
    <server1>;
    <server2>;
    ...
    <serverN>;
}

system {
    <option1>;
    <option2>;
    ...
    <optionN> [<param1>] ... [<paramN>];
}

bpf {
    <probe or kprobe or uprobe>;
}

aggregate {
    <option1>;
    <option2>;
    ...
    <optionN>;
}

query {
    <query1 options>;
}

query {
    <query2 options>;
}

action {
    <action1 options>;
}

action {
    <action2 options>;
}

scheduler {
    <scheduler1 options>;
}

scheduler {
    <scheduler2 options>;
}

x509 {
    <certificate options>;
}

x509 {
    <certificate options>;
}

puppeteer {
    <puppeteer options>;
}
```

<a id="support-environment-variables"></a>

# Поддержка переменных окружения
`__` — separator вложенности contexts
Пример:
```
export ALLIGATOR__ENTRYPOINT0__TCP0=1111
export ALLIGATOR__ENTRYPOINT0__TCP1=1112
export ALLIGATOR__TTL=1200
export ALLIGATOR__LOG_LEVEL=0
export ALLIGATOR__AGGREGATE0__HANDLER=tcp
export ALLIGATOR__AGGREGATE0__URL="tcp://google.com:80"
```
преобразуется в configuration:
```
{
  "entrypoint": [
    {
      "tcp": [
        "1111",
        "1112"
      ]
    }
  ],
  "ttl": "1200",
  "log_level": "0",
  "aggregate": [
    {
      "handler": "tcp",
      "url": "tcp://google.com:80"
    }
  ]
}
```
