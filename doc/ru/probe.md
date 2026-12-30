# Probe modules

**Language / Язык:** [English](../probe.md) | [Русский](probe.md)

Контекст `probe` задаёт переиспользуемые модули blackbox-проверок. Они вызываются по запросу через `GET /probe` на любом HTTP entrypoint, аналогично Prometheus Blackbox Exporter.

Периодические проверки по-прежнему настраиваются через `aggregate { blackbox … }`. Контекст `probe` нужен, когда цель выбирается при запросе (Prometheus, Alertmanager, скрипты).

## Обзор

```
entrypoint {
    handler prometheus;
    tcp 1111;
}

probe {
    name http_2xx;
    prober http;
    follow_redirects 5;
    valid_status_codes 2xx;
    add_label probe:http;
}

probe {
    name icmp;
    prober icmp;
    namespace probes;
    timeout 5s;
    loop 10;
    percent 0.5;
}
```

`namespace` необязателен; без него результаты остаются в `default`.

Запрос:

```
curl 'http://127.0.0.1:1111/probe?module=http_2xx&target=example.com'
```

Встроенных модулей **нет**. Имя `http_2xx` из примера работает только после `probe { name http_2xx; … }`. Неизвестный `module` возвращает HTTP 400 (`no such module '…'`).

- `module` — `name` из блока `probe` (обязательно)
- `target` — host, host:port или суффикс пути, добавляемый к scheme модуля (обязательно)
- `hostname` — опционально Host и TLS SNI (для IP-литерала в `target`)
- `X-Prometheus-Scrape-Timeout-Seconds` — опциональный заголовок; применяется только как таймаут **запущенной** проверки (минус 500 мс, не больше `timeout` модуля). `/probe` по-прежнему не ждёт.

Обработчик собирает полный URL (`http://`, `https://`, `tcp://`, `tls://`, `icmp://`, `ws://`, `unix://`, …) из `prober`, опционального `tls on` и `target`, запускает соответствующий агрегатор **асинхронно** (`smart_aggregator` + `aggregator_oneshot_start`, с oneshot `context_ttl`) и сразу возвращает last-known метрики Prometheus для `host=<target>`. HTTP-ответ не ждёт окончания пробы (`aggregator_oneshot_await` здесь не используется). Первый scrape может быть пустым; следующий видит результат kick. Ключи kick — `probe:<module>:<base>`, чтобы не затирать scheduled `aggregate { blackbox }` того же хоста. Параллельные target делят `name` модуля, но не конфликтуют: oneshot не проходит проверку уникальности имён постоянных datasource.

Kick `GET /probe` — oneshot: агрегатор снимается после окончания проверки (handshake, connect, DNS-ответ, таймаут или ошибка транспорта). WebSocket oneshot снимается после handshake, немедленной ошибки connect или по `timeout` модуля. Успех WebSocket — handshake. DNS выполняется один раз; запрос запускает `resolver_timer`, а `aggregator_oneshot_start` для исходного DNS-carg **не** вызывается. Большинство серий пробы остаются на `GET /metrics` до глобального metric `ttl` (по умолчанию 300 с). DNS-статистика resolver на carg запроса следует `curr_ttl` этого carg (пол TTL ответа), как у обычных resolver scrape, а не полным 300 с, если ответ истекает раньше. Scheduled `aggregate { blackbox … }`, включая `ws://`, остаются постоянными и продолжают reconnect.

`prober grpc` не подставляет `grpc://` в target. Kick-URL — `tcp://host:port` или, при `tls on`, `tls://host:port`. Порт по умолчанию 80, при TLS — 443. Префикс `http://` или `https://` в `target` отбрасывается и не включает TLS.

## Поля

| Поле | Описание |
|------|----------|
| `name` | Имя модуля для параметра `module=` (обязательно) |
| `prober` | `http`, `tcp`, `udp`, `icmp`, `dns`, `websocket` (`ws`), `unix` или `grpc` (обязательно) |
| `namespace` | Пространство имён метрик для результатов пробы (по умолчанию `default`). `/probe` пишет и отдаёт метрики из этого namespace. См. [namespace](namespace.md) |
| `tls` | `on` — HTTPS (`prober http` → `https://`), TLS (`prober tcp` или `prober grpc` → `tls://`), WSS (`prober websocket` → `wss://`) или `tls://unix:` (`prober unix`) |
| `service` | Имя gRPC-сервиса для `prober grpc` (поле 1 `grpc.health.v1.Health/Check`). Без него — проверка всего сервера |
| `timeout` | Таймаут проверки, применяется к async-работе (по умолчанию `5s`) |
| `method` | HTTP-метод: `GET` (по умолчанию), `POST`, `HEAD`, `PUT`, `DELETE`, `PATCH` |
| `body` | Тело HTTP-запроса (inline). Взаимоисключающе с `body_file` |
| `body_file` | Путь к файлу, который читается как тело HTTP-запроса на каждый kick `/probe` (совместимо с blackbox_exporter). Если заданы и `body`, и `body_file`, используется `body_file` |
| `url` | URL nameserver для `prober dns` (`udp://8.8.8.8:53`, `resolver://`, …) или схема unix (`http://unix:`, `unixgram://`) |
| `type` | Тип DNS-запроса для `prober dns` (`a`, `aaaa`, …; по умолчанию `a`) |
| `query_name` | Если задан — режим blackbox: `target` это **nameserver**, `query_name` — имя для резолва. По умолчанию Alligator наоборот (`target` = имя, `url` = сервер) |
| `valid_rcodes` | Допустимые DNS RCODE (`NOERROR`, `NXDOMAIN`, `0`, …). По умолчанию только `NOERROR` |
| `fail_if_answer_matches_regexp` / `fail_if_answer_not_matches_regexp` | Провал DNS-пробы, если объединённая answer-секция совпадает / не совпадает (regex, компиляция при загрузке модуля) |
| `unixgram` | `on` — datagram unix (`unixgram://`) вместо stream |
| `follow_redirects` | Лимит редиректов для HTTP(S) |
| `valid_status_codes` | Допустимые коды ответа (`2xx`, `3xx`, `101`, …). Для HTTP по умолчанию `2xx` |
| `fail_if_body_matches_regexp` / `fail_if_body_not_matches_regexp` | Провал HTTP-пробы, если тело совпадает / не совпадает (regex, компиляция при загрузке модуля) |
| `fail_if_header_matches` / `fail_if_header_not_matches` | Regex-проверки заголовков (`header`, `regexp`, опционально `allow_missing`) |
| `fail_if_ssl` / `fail_if_not_ssl` | Провал, если TLS использовался / не использовался |
| `fail_if_json_not_exists` / `fail_if_json_matches_regexp` | jansson-валидаторы JSON-пути (`path` / `regexp`) |
| `query_response` | Диалог TCP/unix: `expect` (regex), `send`, `expect_bytes`, `starttls` |
| `negative_test` | Инверсия `probe_success` (успех, если проверка не прошла) |
| `payload_size` / `size` | Размер payload ICMP echo (байты) |
| `ttl` | ICMP IP TTL / IPv6 hop limit |
| `tos` | ICMP IP TOS / IPv6 traffic class |
| `interval` | Непрерывный ICMP: один echo на интервал; гистограмма RTT вместо залпа |
| `source_ip_address` | Адрес bind для async-клиента (TCP/UDP и raw-сокет ICMP, IPv4 и IPv6) |
| `probe_ip_version` / `preferred_ip_protocol` | `4`/`ip4` или `6`/`ip6` (семейство адресов ICMP) |
| `loop` | Повторить проверку N раз (статистика потерь ICMP; несколько UDP-пакетов в blackbox) |
| `percent` | Требуемая доля успехов при `loop` (0.0–1.0) |
| `payload` | Тело UDP-запроса и шаблон целостности: ответ должен содержать эту строку байт, иначе `probe_success=0` |
| `ca_file`, `cert_file`, `key_file`, `server_name` | TLS-клиент |
| `tls_verify` | `on` — проверять серверный сертификат |
| `http_proxy_url` / `proxy` | HTTP proxy для запроса |
| `env` / `header` | Дополнительные HTTP (и WebSocket upgrade) заголовки (`env=Header:value`) |
| `add_label` | Labels на emit-метриках при ingest; также на `/probe` OpenMetrics export. В значениях можно подставить `@target@` (полный `target` из `/probe`) или `@target.host@` (хост без порта/пути). Labels discovery GCE/K8s не подставляются |
| `metricstransform` | Перепись ключей/значений labels на ingest и на `/probe` export |
| `metric_name_transform_pattern` / `metric_name_transform_replacement` | Regex-перепись имени на `/probe` OpenMetrics ответе |

## Примеры

ICMP с порогом потерь (из [`src/tests/system/blackbox/alligator.conf`](../../src/tests/system/blackbox/alligator.conf); опциональный `namespace` изолирует метрики `/probe` от default scrape):

```
probe {
    name icmp;
    prober icmp;
    timeout 5000;
    loop 10;
    percent 0.5;
}
```

`loop` пишет gauge последнего залпа `alligator_icmp_replies` / `alligator_icmp_losses` (при успешном `loop 10` это всегда `10` / `0`). Счётчики `alligator_icmp_replies_total`, `alligator_icmp_losses_total` и `alligator_icmp_echoes_total` увеличиваются на этот залп. В Prometheus blackbox_exporter таких метрик нет: один echo и `probe_success`.

HTTPS POST из файла (чтение при kick):

```
probe {
    name http_post_file;
    tls on;
    prober http;
    method POST;
    body_file /etc/alligator/probe-body.json;
    env Content-Type:application/json;
}
```

HTTPS POST:

```
probe {
    name http_post_2xx;
    tls on;
    prober http;
    method POST;
    body '{"ok":true}';
    env X-Token:secret;
}
```

DNS (async resolver; `target` — имя для резолва), WebSocket и Unix:

```
probe {
    name dns_a;
    prober dns;
    url udp://8.8.8.8:53;
    type a;
}

probe {
    name ws_health;
    prober websocket;
}

probe {
    name unix_sock;
    prober unix;
}
```

TCP/UDP/unix stream выставляют `probe_success` на connect (или TLS handshake). Успех WebSocket `/probe` — handshake; oneshot затем закрывается и не делает reconnect. С `query_response` успех — все шаги диалога. ICMP поддерживает IPv6-литералы `icmp://[::1]`. `GET /probe` остаётся async: первый scrape может быть пустым.

TCP SSH-баннер:

```
probe {
    name ssh_banner;
    prober tcp;
    query_response {
        expect "^SSH-2.0-";
        send "SSH-2.0-blackbox-ssh-check";
    }
}
```

DNS в режиме blackbox (`target` — nameserver):

```
probe {
    name dns_google;
    prober dns;
    query_name example.com;
    type a;
    valid_rcodes NOERROR NXDOMAIN;
}
```

UDP echo с проверкой payload и залпом из 3 пакетов (in-process echo-сервер не используется; удалённая сторона должна вернуть payload):

```
probe {
    name udp_echo;
    prober udp;
    payload alligator-probe;
    loop 3;
    percent 0.66;
}

curl 'http://127.0.0.1:1111/probe?module=udp_echo&target=127.0.0.1:7'
```

Regex по answer-секции DNS (провал, если нет A-записи `example.com`):

```
probe {
    name dns_example_a;
    prober dns;
    query_name example.com;
    type a;
    fail_if_answer_not_matches_regexp "example\\.com A ";
}
```

Подстановка `target` в `add_label` на `/probe` (и на ingest `probe_success`):

```
probe {
    name http_target;
    prober http;
    add_label instance:@target@ site:@target.host@;
}

curl 'http://127.0.0.1:1111/probe?module=http_target&target=example.com:443'
```

даёт labels `instance="example.com:443"` и `site="example.com"`.

Унарный gRPC health (`grpc.health.v1.Health/Check`). `probe_success` равен 1 только при grpc-status 0 и статусе здоровья `SERVING`:

```
probe {
    name grpc_plain;
    prober grpc;
    timeout 5s;
}
probe {
    name grpc_svc;
    prober grpc;
    service my.service;
    timeout 3s;
}
probe {
    name grpc_tls;
    prober grpc;
    tls on;
    tls_verify on;
    server_name api.example.com;
    ca_file /etc/alligator/ca.pem;
    service foo.Bar;
}
```

```
curl 'http://127.0.0.1:1111/probe?module=grpc_tls&target=api.example.com'
curl 'http://127.0.0.1:1111/probe?module=grpc_tls&target=https://api.example.com:443'
```

Оба запроса используют `tls on` модуля. Префикс `https://` во втором target игнорируется. Заголовки из `env` / `header` уходят в HTTP/2-запрос.

## Метрики probe

Имена Alligator (`alligator_*`, `aggregator_*`, `x509_*`). Слоя алиасов blackbox_exporter нет. Уникальные `probe_*` остаются там, где нет native-двойника (на **следующем** scrape async `GET /probe`):

| Метрика | Смысл |
|---------|--------|
| `probe_success` | 1, если проверки модуля прошли (инверсия через `negative_test`). Для `prober grpc` это grpc-status 0 и статус здоровья `SERVING` |
| `probe_grpc_status_code` | Разобранный gRPC status. `14` (`UNAVAILABLE`), если connect, TLS или timeout случились до grpc-status. `-1`, если HTTP/2-ответ не разобран |
| `probe_grpc_healthcheck_response` | Серия на каждый `serving_status` (`UNKNOWN`, `SERVING`, `NOT_SERVING`, `SERVICE_UNKNOWN`). Совпавший статус — 1, остальные — 0. Все четыре — 0, если тела health нет |
| `probe_grpc_ssl` | 1, если TLS handshake завершился |
| `probe_failed_due_to_regex` | Выставляется при провале TCP/HTTP regex expect или body matcher |
| `probe_expect_info` | Совпал шаг `query_response` expect |
| `alligator_http_response_status_code` | HTTP status code |
| `alligator_http_response_body_bytes` | Размер HTTP-тела |
| `alligator_session_duration_seconds` | Длительность стадии сессии в секундах (`stage=connect|write|read|tls_handshake|tls_write|tls_read|shutdown|total`) |
| `alligator_dns_resolve_duration_seconds` | Длительность DNS resolve в секундах |
| `alligator_probe_timeout_seconds` | Настроенный timeout модуля |
| `alligator_probe_ip_protocol` | 4 или 6 по семейству сокета / getaddrinfo |
| `x509_cert_not_after` | notAfter TLS-сертификата (Unix seconds) |
| `alligator_icmp_rtt_seconds` | RTT последнего ICMP echo в секундах |
| `alligator_icmp_reply_hop_limit` | TTL/hop-limit последнего ответа (`type=icmp`, `host`). IPv4 — TTL из IP-заголовка; IPv6 — ancillary data `recvmsg` (`IPV6_HOPLIMIT`) |
| `alligator_icmp_reply_ratio` / `alligator_icmp_loss_ratio` | Доля ответов/потерь последнего залпа **0–1** (не проценты) |

Непрерывный ICMP (`interval`) пишет гистограмму `alligator_icmp_response_duration_seconds_*`. HTTP — `alligator_http_request_duration_seconds_*`. HTTP/2 не является отдельным prober. Вне скоупа: HTTP/3, CEL, libjq, OAuth2.

## JSON-конфигурация

Массив `probe` описан в [api.md](api.md). Экспорт текущей конфигурации:

```
curl -s http://127.0.0.1:1111/conf
```

## Связанные разделы

- [blackbox](blackbox.md) — walkthrough с полными конфигами по запросу и по расписанию
- [blackbox parser](parsers/blackbox.md) — периодические проверки через aggregate
- [aggregate.md](aggregate.md) — TLS, proxy и revocation на blackbox URL
- [api.md](api.md) — HTTP endpoints
