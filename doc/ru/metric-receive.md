**Language / Язык:** [English](../metric-receive.md) | [Русский](metric-receive.md)

# Приём метрик

Alligator может стоять перед Prometheus как процесс, который принимает push, отдаёт scrape и выполняет blackbox-проверки по запросу. Здесь — сценарий целиком. Списки полей остаются в [entrypoint](entrypoint.md), [cluster](cluster.md) и [probe](probe.md).

Один процесс слушает несколько портов. HTTP-порты делят правила аутентификации. UDP — нет: у StatsD и plaintext Graphite нет заголовков, поэтому их ограничивают через `allow` / `deny`, а Basic и секрет с периодом оставляют на HTTP-порту, который скрейпит Prometheus.

```
entrypoint {
    handler prometheus;
    tcp 1111;
    format prometheus;
    ttl 5m;
    allow 10.0.0.0/8;
}
```

`GET /` и `GET /metrics` отдают серии, лежащие на этом entrypoint. `ttl` удаляет серии StatsD, Graphite, Pushgateway и OTLP, которые давно не обновлялись. `ttl 0` хранит их до перезапуска.

## Blackbox

Именем blackbox называются две разные задачи.

**По запросу.** Prometheus (или скрипт) вызывает `GET /probe`, в том же виде, что blackbox_exporter. Сначала задайте модуль `probe`. Встроенных имён модулей нет. Обработчик запускает проверку и сразу возвращает последний результат; первый вызов нового target часто пустой.

```
entrypoint {
    handler prometheus;
    tcp 9115;
}

probe {
    name http_2xx;
    prober http;
    valid_status_codes 2xx;
    timeout 5s;
}

probe {
    name icmp;
    prober icmp;
    timeout 5s;
    loop 10;
    percent 0.5;
}
```

```
curl -sG 'http://127.0.0.1:9115/probe' \
  --data-urlencode 'module=http_2xx' \
  --data-urlencode 'target=example.com'
```

`target` — это host или `host:port`. Схему задают `prober` и `tls`. Для HTTPS укажите `tls on` при `prober http`. `prober grpc` вызывает `grpc.health.v1.Health/Check`; TLS задаётся `tls on` у модуля, а не схемой в `target`. Проверки фиксированного списка URL по расписанию — это `aggregate { blackbox … }`, не этот порт. Готовые конфиги для обоих режимов: [blackbox](blackbox.md). Поля: [probe](probe.md) и [парсер blackbox](parsers/blackbox.md).

## StatsD

StatsD принимается entrypoint'ом с `handler prometheus` по умолчанию, по UDP или TCP. Точки в имени становятся подчёркиваниями. `|g` и `|ms` заменяют серию (gauge). `|c` прибавляет к ней. Теги DogStatsD после `#` становятся лейблами.

```
entrypoint {
    handler prometheus;
    udp 127.0.0.1:8125;
    tcp 8125;
    ttl 5m;
    allow 10.0.0.0/8;
}
```

```
printf 'app.queue.depth:12|g|#host:web01\n' | nc -u 127.0.0.1 8125
printf 'app.requests:1|c|#host:web01,env:prod\n' | nc 127.0.0.1 8125
```

В хранилище это `app_queue_depth{host="web01"}` и `app_requests{host="web01",env="prod"}`. `mapping` переписывает имена по glob до записи. См. [entrypoint — mapping](entrypoint.md#mapping).

## Graphite

Plaintext Graphite идёт тем же путём приёма: `name value [timestamp]`. Timestamp игнорируется. Значение заменяет серию, как gauge. Точки в пути становятся подчёркиваниями.

```
entrypoint {
    handler prometheus;
    tcp 2003;
    udp 2003;
    ttl 5m;
    allow 10.0.0.0/8;
    mapping {
        template servers.*.cpu.*;
        name node_cpu;
        label host "$1";
        label mode "$2";
        match glob;
    }
}
```

```
printf 'servers.web01.cpu.user 12.5 %s\n' "$(date +%s)" | nc 127.0.0.1 2003
```

С таким mapping серия — `node_cpu{host="web01",mode="user"}`. Без mapping имя будет `servers_web01_cpu_user`: `web02` — это другое имя, а не лейбл `host`. Два агента с одним и тем же путём по-прежнему затирают один gauge.

Текстовый Pushgateway на `POST /metrics/job/...` — HTTP-вариант того же приёма. Формат описан в [entrypoint](entrypoint.md#pushgateway-body-formats). `metric_aggregation count` суммирует counter и histogram Pushgateway внутри Alligator. StatsD и Graphite сами выбирают прибавление или замену через `|c` и голое значение, поэтому эта опция к ним не относится.

## OTLP

OTLP-метрики принимаются на том же HTTP entrypoint с `handler prometheus` по `POST /v1/metrics` — обычный HTTP-путь OpenTelemetry для метрик (в collector по умолчанию порт `4318`; здесь любой настроенный `tcp` / `tls`). Направьте OTLP HTTP exporter на этот listen-адрес; путь остаётся `/v1/metrics`. OTLP/gRPC exporters используют отдельный listener с `handler otlp_grpc`; см. [OTLP/gRPC](#otlpgrpc) ниже.

Кодировки тела:

- **JSON** — `ExportMetricsServiceRequest` с массивом `resourceMetrics` (по умолчанию, если тело похоже на JSON)
- **Protobuf** — тот же запрос в OTLP wire format, если `Content-Type` — `application/x-protobuf`, `application/protobuf` или `application/octet-stream`, либо если тело не JSON
- **gzip** — `Content-Encoding: gzip` распаковывается до разбора JSON или protobuf. Другие кодировки, например `br` или `deflate`, отвечают `415`. Обрезанное gzip-тело или inflate bomb сверх лимита 16 МиБ отвечает `400`.

В хранилище попадают только number data points типа **gauge** и **sum**. Histogram, exponential histogram и summary игнорируются. Монотонный sum помечается как counter для exposition; немонотонные sum и gauge — как gauge. Каждый push **заменяет** значение серии (абсолютные значения OTLP), а не прибавляет, как StatsD `|c`.

Атрибуты resource и data point становятся лейблами (сливаются; сначала resource). В ключах атрибутов остаются буквы, цифры, `_`, `:`, `.` и `-`; остальные символы заменяются на `_`. Имена метрик проходят тот же Prom/StatsD validator и normalizer, что и другие push-пути.

```
entrypoint {
    handler prometheus;
    tcp 4318;
    ttl 5m;
    allow 10.0.0.0/8;
}
```

```
curl -sS -D- http://127.0.0.1:4318/v1/metrics \
  -H 'Content-Type: application/json' \
  -d '{
  "resourceMetrics": [{
    "resource": {
      "attributes": [
        {"key": "service.name", "value": {"stringValue": "demo"}}
      ]
    },
    "scopeMetrics": [{
      "metrics": [{
        "name": "demo_queue_depth",
        "gauge": {
          "dataPoints": [{
            "asDouble": 12,
            "attributes": [
              {"key": "host", "value": {"stringValue": "web01"}}
            ]
          }]
        }
      }]
    }]
  }]
}'
```

Успешный приём отвечает `202` с `{"linesOk":N,"linesInvalid":M}`. Не-`POST` — `405`. Неразбираемое тело — `400`. Если в разобранном payload есть невалидные data points, тоже `400`, со счётчиками в теле. После scrape пример выше выглядит как `demo_queue_depth{service.name="demo",host="web01"}`.

`metric_filter`, `add_label` и `metricstransform` на этом пути работают так же, как для StatsD / Pushgateway. Auth на entrypoint закрывает `/v1/metrics` вместе с остальными HTTP-push.

HTTP-приём по-прежнему сохраняет только number points типа gauge и sum. Histogram, exponential histogram и summary игнорируются. Чтобы **отправлять** метрики наружу как OTLP, используйте [action](action.md) с `serializer otlp`, `otlp_protobuf` или `otlp_grpc`.

## OTLP logs

OTLP-логи принимаются на том же HTTP entrypoint с `handler prometheus` по `POST /v1/logs` (JSON или protobuf, те же правила Content-Type, что у `/v1/metrics`, включая `Content-Encoding: gzip`). Каждый `logRecord` становится одним flat JSON document в `log_channel_out`:

| OTLP | поле документа |
|------|----------------|
| `body` | `message` |
| `timeUnixNano` / `observedTimeUnixNano` | `@timestamp` (RFC3339) |
| `severityText` / `severityNumber` | `severity` / `severity_number` |
| resource + record `attributes` | flat keys (при коллизии побеждает record) |
| `traceId` / `spanId` | `trace_id` / `span_id` |

```
log_channel {
    name otlp-logs;
    dest "http://writer:secret@logs.example.com:9200/otlp-logs/_bulk";
    log_format elastic;
}

entrypoint {
    handler prometheus;
    tcp 4318;
    log_channel_out otlp-logs;
    # опциональный VRL remap (top-level vrl { name otlp_remap; script ... })
    # vrl otlp_remap;
}
```

Направьте OTLP HTTP exporter на listen-адрес; путь остаётся `/v1/logs`. Без `log_channel_out` records считаются, но не отправляются (warn на запрос).

Опциональный `vrl <name>` на entrypoint запускает скомпилированную VRL-программу с flat document как event. Emit через `.log` / `.logs`, либо без них — целиком remapped event object. Если `vrl` задан, но программа не загружена, record отбрасывается (`linesInvalid`). На sync-пути `http_request` / `dns_lookup` / `reverse_dns` отключены (ошибка, без egress).

Жёсткие лимиты на запрос: 10000 `logRecords`, 128 attributes на record. Mapped-поля (`message`, `@timestamp`, `severity`, `severity_number`, `trace_id`, `span_id`) нельзя перезаписать attributes. На открытых портах предпочтительны `auth` и `limit` на entrypoint.

Ответ как у metrics: `202` + `{"linesOk":N,"linesInvalid":M}`; любой invalid record → `400` с теми же счётчиками. Метрики: `alligator_otlp_logs_records_total{result}`, `alligator_otlp_logs_requests_total{status}`.

gRPC-экспорт логов идёт на `handler otlp_grpc` на отдельном порту; см. [OTLP/gRPC](#otlpgrpc).

## OTLP traces

OTLP traces принимаются на том же HTTP entrypoint с `handler prometheus` по `POST /v1/traces` (JSON или protobuf, те же правила Content-Type, что у `/v1/metrics`, включая `Content-Encoding: gzip`). gRPC-экспорт traces идёт на `handler otlp_grpc`; см. [OTLP/gRPC](#otlpgrpc).

Каждый span обрабатывается отдельно. В лог-строках остаётся `trace_id`, поэтому хранилище логов может их сгруппировать; waterfall рисует Jaeger или Tempo после `forward`. Tail sampling и service graph остаются на этих бэкендах:

- **Forward.** Если задан `otlp_traces { forward <url>; forward_enable on; }`, payload ingest и `Content-Type` ставятся в очередь на этот Jaeger / OTLP HTTP URL (async HTTP oneshots). Gzip-тело сначала распаковывается, затем пересылается с исходным `Content-Type` (JSON или protobuf). Ingest handler не ждёт бэкенд. Локальные фильтры метрик/логов не меняют пересылаемый payload. Одновременно допускается до **64** незавершённых forward; лишние payload отбрасываются (`alligator_otlp_traces_forward_total{result="drop"}`). У каждого forward свой ключ aggregator (monotonic id), параллельные POST на один URL не схлопываются. `user:pass@host` в URL уходит как HTTP Basic auth на бэкенд (пароль в лог не пишется). TLS forward — обычная клиентская проверка для хоста Jaeger; сертификат/ключ/CA **сервера** entrypoint не подставляются как клиентские к Jaeger. `forward_enable off` сохраняет URL в конфиге, но отключает forward после reload (`/conf` возвращает `forward_enable`).
- **Метрики.** RED counters и histogram длительности с жёстким allowlist лейблов. Лейблы по умолчанию: `service.name`, `span.name`, `span.kind`, `status.code`. `trace_id`, `span_id`, `db.statement`, `url.full` и user id никогда не становятся metric labels. Виды span по умолчанию: `server`, `client`, `consumer`, `producer`. `internal` исключён, пока его явно не указать в `include_kind`.
- **Логи.** Один JSON document на span и на span event в `log_channel_out`, по умолчанию **только ошибки**. В каждой строке есть `trace_id`. Опциональный entrypoint `vrl` remap'ит document так же, как для `/v1/logs`. Исключаемые attributes по умолчанию: `db.statement`, `http.request.header.authorization`.

```
otlp_traces {
    name default;
    forward http://jaeger.example:4318/v1/traces;
    metrics {
        enable on;
        include_kind server client consumer producer;
        exclude_kind internal;
        include_service checkout payments;
        min_duration 0;
        label service.name;
        label span.name;
        label span.kind;
        label status.code;
        label http.route;
        label http.request.method;
        label http.response.status_code;
        label db.system;
        histogram traces_span_duration_seconds;
        counter traces_span_calls_total;
        counter traces_span_errors_total;
    }
    logs {
        enable on;
        emit span;
        emit event;
        when error;
        slow 500ms;
        include_service checkout payments;
        exclude_attr db.statement;
        exclude_attr http.request.header.authorization;
    }
}

log_channel {
    name traces-logs;
    dest "http://writer:secret@logs.example.com:9200/traces-logs/_bulk";
    log_format elastic;
}

entrypoint {
    handler prometheus;
    tcp 4318;
    otlp_traces default;
    log_channel_out traces-logs;
    # опциональный VRL remap
    # vrl traces_logs;
}
```

Если на entrypoint нет `otlp_traces`, `/v1/traces` всё равно принимается со встроенными defaults (метрики включены, логи ошибок, без forward). Если entrypoint ссылается на несуществующий блок `otlp_traces`, пишется **WARN** и применяются те же defaults. При `logs { enable on; }` без `log_channel_out` (и без entrypoint `vrl`) span-логи учитываются, но не отправляются — WARN как у OTLP logs. `exclude_*` побеждает `include_*`. Пустой `include_service` означает все сервисы. Пустой список `label` откатывается к безопасному набору по умолчанию. Имена counter/histogram нормализуются как у остальных OTLP metrics (включая суффиксы `_bucket` / `_sum` / `_count`).

Ключи лейблов сохраняют точки OTLP (`service.name`), как при ingest `/v1/metrics`. Histogram buckets — обычные Prometheus seconds: `0.005 0.01 0.025 0.05 0.1 0.25 0.5 1 2.5 5 10`.

Пример после error server span `POST /checkout` длительностью 120ms:

- `traces_span_calls_total{service.name="checkout",span.name="POST /checkout",span.kind="server",status.code="ERROR"}`
- `traces_span_errors_total{...}`
- `traces_span_duration_seconds_bucket` / `_sum` / `_count`

Log documents повторяют flattening OTLP logs: `@timestamp` RFC3339, `message`, `severity`, resource attributes как плоские ключи, плюс `trace_id`, `span_id`, `parent_span_id`, `span_name`, `span_kind`, `duration_ms`, `status_code`, `status_message`.

```
curl -sS -D- http://127.0.0.1:4318/v1/traces \
  -H 'Content-Type: application/json' \
  -d '{
  "resourceSpans": [{
    "resource": { "attributes": [
      {"key": "service.name", "value": {"stringValue": "checkout"}}
    ]},
    "scopeSpans": [{ "spans": [{
      "traceId": "4bf92f3577b34da6a3ce929d0e0e4736",
      "spanId": "00f067aa0ba902b7",
      "name": "POST /checkout",
      "kind": 2,
      "startTimeUnixNano": "1700000000000000000",
      "endTimeUnixNano": "1700000000120000000",
      "status": { "code": 2, "message": "checkout failed" }
    }]}]
  }]
}'
```

Жёсткие лимиты на запрос: 10000 spans, 128 attributes на span, 128 events на span. Ответ как у metrics/logs: `202` + `{"linesOk":N,"linesInvalid":M}`; любой invalid span → `400`. В JSON обязателен массив `resourceSpans` (пустой массив допустим); прочий JSON-object → `400`. Обрезанный или битый protobuf после начала trace payload → `400` (часть spans могла уже попасть в метрики/логи). Счётчики: `alligator_otlp_traces_spans_total{result}`, `alligator_otlp_traces_requests_total{status}`, `alligator_otlp_traces_forward_total{result}` (`ok` / `fail` / `drop`).

`GET /v1/traces` (и `GET /v1/metrics`, `GET /v1/logs`) отвечает **405** — эти пути не для scrape.

`authorize` entrypoint и лимиты размера тела действуют как для остальных push на том же listener. `Content-Encoding: gzip` принимается; `br` и `deflate` по-прежнему отвечают `415`.

## OTLP/gRPC

Стандартные OpenTelemetry gRPC exporters говорят на HTTP/2, а не на HTTP-пути `/v1/*`. Их направляют на отдельный entrypoint. Такие exporters часто ходят на порт `4317`; Alligator слушает тот `tcp` или `tls`, который вы задали.

```
entrypoint {
    handler otlp_grpc;
    tcp 4317;
    ttl 5m;
    allow 10.0.0.0/8;
    log_channel_out otlp-logs;
    otlp_traces default;
    # grpc_max_recv 4m;
    # grpc_max_inflate 16m;
}
```

Cleartext-клиенты используют HTTP/2 prior knowledge (`PRI * HTTP/2.0`). h2c Upgrade нет, и этот listener не обслуживает `/metrics`, `/api/v1` и HTTP `/v1/metrics|logs|traces`. Scrape и HTTP ingest оставляйте на `handler prometheus`.

На `tls` listener выбирает ALPN `h2` и закрывает клиентов, которые его не согласовали.

Только unary Export:

- `/opentelemetry.proto.collector.metrics.v1.MetricsService/Export`
- `/opentelemetry.proto.collector.logs.v1.LogsService/Export`
- `/opentelemetry.proto.collector.trace.v1.TraceService/Export`

Успешный вызов возвращает HTTP/2 `:status 200`, `content-type: application/grpc`, несжатый Export response и trailer `grpc-status: 0`. Ошибки тоже идут с HTTP/2 `200` и gRPC trailer: `12` неизвестный method, `3` плохой content-type / gzip / protobuf, `9` отклонённый `limit { }` в конфиге, `16` нет auth, `7` отклонённый auth или authorize, `8` rate limit или payload сверх лимита, `14` нет parser context. Отказ `allow` ACL закрывает TCP-соединение до любого HTTP/2 или gRPC ответа (trailer `grpc-status` не отправляется).

gzip принимается, когда gRPC compress flag равен `1` и `grpc-encoding` — `gzip`. Сервер объявляет `grpc-accept-encoding: gzip`. Ответы остаются несжатыми. Лимиты по умолчанию: 4 МиБ compressed (`grpc_max_recv`) и 16 МиБ inflated (`grpc_max_inflate`). На одном соединении допускается не больше 32 одновременных streams.

`allow`, `auth`, `authorize`, `limit`, `log_channel_out` и `otlp_traces` используют ту же политику entrypoint, что и HTTP ingest. Auth читается из gRPC metadata (`authorization`, настроенные authorize header/cookie и значения `bind header`), а не из HTTP/1 тела `401`. Правила rate-limit могут задаваться путём Export выше или соответствующим HTTP-путём (`/v1/metrics`, `/v1/logs`, `/v1/traces`); явное правило на Export-path по-прежнему матчит только этот RPC. Отклонённый блок `limit { }` не оставляет gRPC без лимита — Export завершается с `grpc-status: 9`. Обработка traces совпадает с HTTP `/v1/traces`: RED-метрики, опциональные логи ошибок и опциональный HTTP protobuf forward после inflate.

Счётчики: `alligator_otlp_grpc_requests_total{signal,status}`, `alligator_otlp_grpc_connections_total`, `alligator_otlp_grpc_streams_total`, `alligator_otlp_grpc_gzip_total{result}`, `alligator_otlp_grpc_auth_failures_total` и `alligator_otlp_grpc_drops_total`.

Оставшиеся ограничения относительно полного Collector: только unary Export (нет streaming RPC и Jaeger Query), только gzip (`deflate` / `snappy` / `zstd` отвечают `12`), HTTP/1 и HTTP/2 не мультиплексируются на одном порту.

Направьте exporter на тот же listen-адрес, что у entrypoint. Для примера выше:

```
OTEL_EXPORTER_OTLP_PROTOCOL=grpc
OTEL_EXPORTER_OTLP_ENDPOINT=http://127.0.0.1:4317
OTEL_EXPORTER_OTLP_COMPRESSION=gzip
```

## Кластер, gauge и несколько хостов

Для counter и histogram кластер не нужен: их агрегируют через PromQL (`sum`, `rate`, `histogram_quantile`). Для gauge он нужен.

Когда отказоустойчивость не требуется, ставьте Alligator на каждый сервер и скрейпьте этот хост. Gauge остаётся там, куда его отправили.

Чтобы разложить писателей по нескольким Alligator без oplog, закрепите клиента за узлом липкими сессиями в nginx (`ip_hash` или sticky cookie).

`DELETE /metrics/job/...` удаляет серии только на узле, который принял запрос. Это работает для установки per-host и для липких сессий на балансировщике. Если запрос может попасть на любой узел, серию снимают через `ttl`, а не через DELETE.

`cluster { type oplog }` копирует принятые сэмплы на другие узлы Alligator. `sharedlock` — другой тип: crawl `aggregate` выполняется на одном узле и не реплицирует push.

Каждый приёмник перечисляет одни и те же servers и ставит `instance` в свой `host:port` из этого списка. Строка должна совпадать.

```
cluster {
    name recv;
    type oplog;
    size 10000;
    sharding_key __name__;
    replica_factor 2;
    servers recv1.example:1111 recv2.example:1111;
}

entrypoint {
    handler prometheus;
    tcp 1111;
    udp 8125;
    cluster recv;
    instance recv1.example:1111;
    ttl 5m;
}
```

У `recv2` тот же блок с `instance recv2.example:1111`.

`sharding_key __name__` (значение по умолчанию) кладёт все сэмплы одного имени метрики на один primary. `replica_factor 2` хранит эту копию и ещё на одном узле. Gauge не суммируется: на primary побеждает последнее значение серии, реплика хранит то же значение. StatsD `|c` по-прежнему прибавляется на primary. Копия на другом узле зависит от типа. Копии counter и histogram прибавляются. Копии gauge и untyped заменяются. Сэмплы StatsD и Graphite — untyped, пока не включён `metric_aggregation`, поэтому их реплики заменяют значение.

Поэтому нужен лейбл хоста. Два агента, которые шлют `queue_depth` без лейбла, — это одна серия, и более поздний gauge затирает ранний на узле, которому принадлежит это имя. Шлите `queue_depth` с `host=web01` и `host=web02`, и обе серии останутся. Чтобы привязать серию к хосту, а не к имени, задайте `sharding_key host` (в хеш попадает значение лейбла; отсутствующий лейбл ключ не добавляет).

Primary пишет серию в namespace entrypoint. Копия реплики лежит в `<cluster>:<primary-instance>`, например `recv:recv1.example:1111`. Её отдают так: `GET /metrics?namespace=recv:recv1.example:1111`. `GET /oplog` показывает журнал репликации. См. [cluster](cluster.md).

## Кто может пушить и скрейпить

HTTP-аутентификация задаётся на entrypoint. Она закрывает scrape, Pushgateway, OTLP `/v1/metrics`, `/probe` и API. UDP она не закрывает.

Статические способы: `auth basic`, `auth bearer` и `auth other`. Достаточно любого одного. Нет учётных данных — 401. Данные есть, но не подошли — 403.

Секрет с периодом — вторая группа. `GET /authorize` отдаёт текущий код и сам предыдущий код не требует. `period` — размер бакета. Клиент может прислать текущий бакет или соседний с любой стороны. `validate cookie` читает cookie. `validate header` читает `header_name` (по умолчанию `X-Alligator-Auth`). Это не заголовок `Authorization`. `bind remote_addr`, `bind header <name>` и `bind cookie <name>` привязывают код к адресу принятого клиента, заголовку и cookie. Те же значения нужны и при выпуске кода, и на следующих запросах. См. [authorize](entrypoint.md#authorize).

`satisfy` соединяет две группы:

| Конфиг | Запрос принимается, когда |
|--------|---------------------------|
| `satisfy any` (по умолчанию) | прошёл basic/bearer/other или верен код с периодом |
| `satisfy all` | прошли оба |

`GET /authorize` пропускает только проверку кода с периодом. При `satisfy all` и `auth basic` для выдачи кода всё ещё нужен пароль.

Basic **или** cookie:

```
entrypoint {
    handler prometheus;
    tcp 1111;
    auth basic metrics:change-me;
    satisfy any;
    authorize {
        secret change-me-too;
        period 30s;
        set cookie;
        validate cookie;
        cookie_name alligator_auth;
    }
}
```

```
curl -sD- -u metrics:change-me http://127.0.0.1:1111/authorize
curl -s -u metrics:change-me http://127.0.0.1:1111/metrics
curl -s --cookie alligator_auth=<hex> http://127.0.0.1:1111/metrics
```

Заголовок вместо cookie: `set header`, `validate header`, затем `X-Alligator-Auth: <hex>` на scrape или push. `set json` возвращает `{"secret","period","expires"}`, если клиенту не нужен `Set-Cookie`. `expires` в JSON — конец текущего бакета. Код остаётся годным ещё и на следующем бакете.

Basic **и** заголовок:

```
entrypoint {
    tcp 1111;
    auth basic metrics:change-me;
    satisfy all;
    authorize {
        secret change-me-too;
        period 30s;
        set json;
        validate header;
        header_name X-Alligator-Auth;
    }
}
```

```
code=$(curl -s -u metrics:change-me http://127.0.0.1:1111/authorize | sed -n 's/.*"secret":"\([0-9a-f]*\)".*/\1/p')
curl -s -u metrics:change-me -H "X-Alligator-Auth: $code" http://127.0.0.1:1111/metrics
```

`allow` / `deny` по-прежнему проверяются в момент accept, до этой HTTP-проверки. См. [entrypoint — auth](entrypoint.md#auth) и [authorize](entrypoint.md#authorize).

## Что оставить

`metric_filter` отбрасывает сэмплы на приёме, до `add_label` и `metricstransform`. Лейбл, добавленный через `add_label`, в фильтре не виден. Exclude побеждает. Если есть хотя бы одно правило `include`, имя должно совпасть с одним из них.

```
entrypoint {
    handler prometheus;
    tcp 1111;
    udp 8125;
    metric_filter {
        include ^app_ match_type regexp;
        include ^node_cpu match_type regexp;
        include ^probe_ match_type regexp;
        exclude_label env test match_type strict;
    }
}
```

Фильтр только из include отбрасывает и серии `alligator_*`, принятые в том же context, включая метрики сессий. Добавьте include на нужные имена или оставьте только exclude. Первый блок `metric_filter` на entrypoint побеждает. Следующие блоки игнорируются. См. [entrypoint — metric_filter](entrypoint.md#metric_filter).
