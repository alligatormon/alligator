**Language / Язык:** [English](../entrypoint.md) | [Русский](entrypoint.md)

# Entrypoint
Entrypoint нужен для включения портов, через которые Prometheus pull daemon'ы могут собирать информацию.
Конфигурация Alligator поддерживает список entrypoints, что даёт возможность иметь много разных портов для разных целей.

<br>
<p align="center">
<h1 align="center" style="border-bottom: none">
    <img alt="alligator-cluster-entrypoint" src="../images/entrypoint.jpeg"></a><br>
</h1>
<br>
<br>
</p>

Функциональность entrypoint включает:
- Push data interface
- Возврат метрик
- Alligator API
- Replication log для конфигурации [cluster](https://github.com/alligatormon/alligator/blob/master/doc/cluster.md).

Сценарий StatsD, Graphite, OTLP `/v1/metrics`, `/v1/logs` и `/v1/traces`, blackbox `/probe`, gauge в кластере, авторизации и `metric_filter`: [приём метрик](metric-receive.md).

Полное описание
```
entrypoint {
    log_level <time>;
    log_channel <channel_name>;
    log_channel_raw <channel_name>;
    return [empty|on]>;
    auth <basic|bearer|other> <user:password|token|secret>;
    auth_header <header_name>;
    satisfy [any|all];
    authorize {
        secret <master>;
        period <seconds>;
        set [cookie|header|json];
        validate [cookie|header];
        cookie_name <name>;
        header_name <name>;
        bind remote_addr;
        bind header <name>;
        bind cookie <name>;
    }
    limit {
        path <path>;
        rps <запросов в секунду>;
        key remote_addr;
        key header <name>;
        key cookie <name>;
    }
    header <name> <value>;
    ttl <time to live>;
    read_metric_interval <seconds>;
    tcp <port>;
    tcp <addr>:<port>;
    tls <port>;
    tls <addr>:<port>;
    udp <port>;
    udp <addr>:<port>;
    unixgram <path/to/socket>;
    unix <path/to/socket>;
    allow <CIDR>;
    deny <CIDR>;
    api [on|off];
    tls_certificate <path>;
    tls_key <path>;
    tls_ca <path>;
    tls_verify [on|off];
    tls_verify_client [off|optional|require];
    tls_crl <path>;
    tls_crl_scope [leaf|chain];
    tls_ocsp [on|off];
    tls_ocsp_responder <http://url>;
    tls_ocsp_proxy <http://proxy:port>;
    tls_ocsp_timeout <time>;
    tls_ocsp_cache_ttl <time>;
    tls_revocation_mode [soft|hard];
    tls_ocsp_fetch [background|inline];
    handler <handler>;
    grpc_max_recv <size>;
    grpc_max_inflate <size>;
    otlp_traces <name>;
    pingloop <number>;
    metric_aggregation [off|count]; # for counting histograms and counter datatypes as aggregation gateway
    format [openmetrics|prometheus]; # metrics exposition format for prometheus handler (default: openmetrics)
    add_label <name>:<value>;
    metric_name_transform_pattern <regex>;
    metric_name_transform_replacement <string>;
    metricstransform { ... };
    metric_filter {
        include <name|regex> match_type strict|regexp;
        exclude <name|regex> match_type strict|regexp;
        include_label <label> [<value>] match_type strict|regexp;
        exclude_label <label> [<value>] match_type strict|regexp;
    };
    metric_include <name|regex> match_type strict|regexp;
    metric_exclude <name|regex> match_type strict|regexp;
    metric_include_label <label> [<value>] match_type strict|regexp;
    metric_exclude_label <label> [<value>] match_type strict|regexp;
    # Prometheus histograms: TYPE histogram on base name (ut_hist) or on components
    # (ut_hist_bucket / _sum / _count) are merged into one family on scrape/export
    cluster <cluster_name>;
    instance <instance_name>;
    threads <number of threads>;
    lang <lang>;
    mapping {
        template <template>;
        name <name>;
        label <label_name> <label_value>;
        buckets <buckets 1> <buckets 2> ... <buckets N>;
        le <le 1> <le 2> ... <le N>;
        quantiles <quantile 1> <quantile 2> ... <quantile N>;
        percentile_buffer_min <N>;
        percentile_calc_every <N>;
        quantile_window <seconds>;
        quantile_window_empty delete|zero;
        match [glob];
    }
}
```

## log\_level
По умолчанию: off\
Множественное: нет\
Задаёт уровень логирования для этого context. Единицы для этой опции описаны в [документе](https://github.com/alligatormon/alligator/blob/master/doc/configuration.md#available-log-levels)

```
entrypoint {
    log_level debug;
    tcp 1111;
}
```

## return
По умолчанию: on\
Множественное: нет\
Возможные значения:
- on
- empty

Включение или отключение body ответа на запросы. Полезно для портов Alligator, доступных из интернета, как решение для приёма метрик Pushgateway из JavaScript браузера.

## auth
По умолчанию: -\
Множественное: да

Возможные значения:
- `basic <user>:<password>`
- `bearer <token>`
- `other <secret>`

Опция "auth" позволяет использовать методы HTTP-аутентификации для доступа к этому порту.

Поддерживаются три типа HTTP-аутентификации: Basic, Bearer и простой secret. Basic authentication включает использование [login/password](https://datatracker.ietf.org/doc/html/rfc7617) для HTTP-аутентификации, Bearer authentication — статически заданных [tokens](https://datatracker.ietf.org/doc/html/rfc6750).
Тип "other" — пользовательский метод Alligator, который разрешает только статически заданные secret'ы в конфигурационном файле и сравнивает переданный клиентом header для проверки.

Alligator отвечает HTTP status code 401, если данные аутентификации не указаны, и 403, если аутентификация не прошла.

Конфигурация позволяет комбинировать несколько методов в одном context. Например, следующая конфигурация включает аутентификацию через любой из следующих header:
```
entrypoint {
    auth basic root:qwerty;
    auth basic user:password;
    auth bearer ZV0aFdP2kx44WVWRSkFCQsDhKvAHuA6Hhw4Kzr6OhoGe13RKxyUjgZo7ODco34sq;
    auth bearer F89rMiV1h8YyVhMIk9rI1GLSxW3fquSHCjf1PuAReABa47ivUbjshmTVZkD5bpXs;
    auth other LUTTK4SrdH;
    auth other RiLJXWD3Xu;
    tcp 1111;
}
```

Примеры авторизации на Alligator:
```
$ curl -w '%{response_code}\n' -u nouser:nopassword http://localhost:1111
403
$ curl -w '%{response_code}\n' -u root:qwerty http://localhost:1111
200
$ curl -w '%{response_code}\n' -H "Authorization: Bearer ZV0aFdP2kx44WVWRSkFCQsDhKvAHuA6Hhw4Kzr6OhoGe13RKxyUjgZo7ODco34sq" http://localhost:1111
200
$
```

## auth_header
По умолчанию: Authorization\
Множественное: нет

Эта опция позволяет изменить имя authorization header на другое.

## satisfy
По умолчанию: any\
Множественное: нет

Возможные значения:
- `any`
- `all`

`satisfy` соединяет группу статической аутентификации (`auth basic`, `auth bearer`, `auth other` — достаточно любого одного метода) с группой одноразового секрета `authorize`. На `allow` / `deny` это не влияет.

- `any` — запрос проходит, если успешна хотя бы одна группа. Так и есть по умолчанию, когда заданы обе группы.
- `all` — должны пройти обе группы.

Если задана только одна группа, требуется именно она, а `satisfy` не используется. `OPTIONS` по-прежнему не проверяется. `GET /authorize` пропускает только проверку временного секрета; статическая аутентификация на этом пути остаётся, если она настроена.

Нет учётных данных — HTTP 401. Данные есть, но не совпали — HTTP 403.

## authorize
По умолчанию: выключено\
Множественное: нет

Выдаёт временный секрет на `GET /authorize` и требует его на остальных запросах. Без `bind` код — это HMAC-SHA256 от строки `master_secret || ":" || decimal_time_bucket` (ключ HMAC — сам master secret), в виде 64 шестнадцатеричных символов в нижнем регистре. `period` — длина бакета в секундах (`10`, `10s`, `1m` и другие суффиксы времени). Подходит код текущего бакета и соседних ±1, чтобы пережить небольшой рассинхрон часов.

Мастер-секрет и выданный код в лог не пишутся.

`GET /authorize` сам секрет не требует: иначе первый код было бы неоткуда взять. Статический `auth` на этом запросе действует. Если включён только `authorize`, для выпуска кода HTTP-аутентификация не нужна (IP `allow` / `deny` не меняются).

`set` задаёт, как отдаётся код:
- `cookie` (по умолчанию) — `200` и `Set-Cookie: <cookie_name>=<hex>; Path=/; Max-Age=<period>; HttpOnly`
- `header` — `200` и заголовок ответа `<header_name>: <hex>`
- `json` — `200`, `Content-Type: application/json`, тело `{"secret":"<hex>","period":<P>,"expires":<unix>}`. `expires` — unix-время конца текущего бакета

`validate` задаёт, куда клиент кладёт код в следующих запросах: `cookie` (по умолчанию) или `header`. Сочетание `set json` и `validate header` нормально: `/authorize` отвечает JSON, а дальше код едет в заголовке. Заголовок authorize не занимает `Authorization`, поэтому basic и временный секрет можно требовать вместе (`satisfy all`).

`bind` подмешивает клиента в сообщение HMAC, в том порядке, в каком строки записаны. Опцию можно повторять, не больше 8 раз. Ключ HMAC по-прежнему мастер-секрет. Бакет и каждое значение записаны с десятичным префиксом длины, поэтому на `GET /authorize` и на следующем запросе должны быть те же значения.

- `bind remote_addr` — адрес принятого TCP-клиента, без порта. IPv4-mapped IPv6 записывается как IPv4. У unix-сокета адреса нет.
- `bind header <name>` — этот заголовок запроса. Имя не совпадает с `header_name`.
- `bind cookie <name>` — эта cookie. Имя не совпадает с `cookie_name`.

Нет заголовка или cookie, либо одно и то же имя пришло дважды, на `GET /authorize` — HTTP 400. Нет адреса клиента — HTTP 500. На остальных запросах код, который не сходится с этими значениями, — HTTP 403. Заголовок или cookie, которые клиент выбирает сам, только отличают клиентов с разными значениями. Несколько строк `bind header` или `bind cookie` требуются все сразу, у каждой своё имя. Если запись `bind` отвергнута (неизвестный тип, нет имени, лишнее имя или это имя заголовка/cookie с кодом), entrypoint отвечает отказ на каждый запрос.

```
entrypoint {
    auth basic user:pass;
    satisfy any;
    authorize {
        secret change-me;
        period 10s;
        set cookie;
        validate cookie;
        cookie_name alligator_auth;
        header_name X-Alligator-Auth;
        bind remote_addr;
        bind header X-Client;
        bind cookie sid;
    }
    tcp 9091;
}
```

```
$ curl -sD- -u user:pass -H 'X-Client: scraper-a' --cookie sid=sess-1 http://localhost:9091/authorize
$ curl -s -u user:pass -H 'X-Client: scraper-a' --cookie 'sid=sess-1; alligator_auth=<hex>' http://localhost:9091/metrics
```

## limit
По умолчанию: выключено\
Множественное: да

Ограничивает число HTTP-запросов к точному пути. Строка запроса не учитывается: `path /authorize` совпадает с `/authorize` и `/authorize?x=1` и не совпадает с `/authorized` или `/authorize/`. Лимит общий для всех методов, включая неуспешную аутентификацию и `OPTIONS`. Проверка выполняется до выпуска кода на `GET /authorize`.

`rps` — целое число запросов в секунду, не меньше 1. После паузы можно сразу отправить `rps` запросов, дальше не чаще одного за `1/rps` секунды. Лишний запрос получает HTTP 429 и `Retry-After`.

Блок `limit`, который нельзя установить (нет `path`, `rps` меньше 1, неизвестный `key` или не хватило памяти на таблицу), заставляет entrypoint отвечать HTTP 500 на каждый запрос. Путь при этом не остаётся без ограничения.

Без строк `key` все клиенты entrypoint делят одну корзину. Каждая строка `key` входит в один идентификатор корзины, в порядке записи. Запрос проходит, только если бюджет есть в каждом блоке `limit` с этим путём, поэтому второй блок — это отдельный бюджет.

- `key remote_addr` — адрес принятого TCP-клиента, без порта
- `key header <name>` — этот заголовок запроса
- `key cookie <name>` — эта cookie

Пустое или отсутствующее значение попадает в общую корзину и от лимита не освобождает. Имена заголовка и cookie проверяются так же, как имена `bind`. Для ключей хранится не больше 4096 живых корзин. Корзина без запросов 60 секунд может быть занята заново. Новое значение при полной таблице — HTTP 429, поэтому заголовок или cookie, которые выбирает клиент, не дают бесконечно много отдельных бюджетов. Полная таблица не вытесняет уже занятую корзину. Если ключ выбирает клиент, добавьте на тот же путь второй `limit` без `key`: общая корзина продолжает действовать и после заполнения таблицы. `remote_addr` — это принятый TCP-адрес, а не `X-Forwarded-For`.

Потоки `threads` делят одну таблицу: `threads 4` не превращает 10 rps в 40. Разные порты считаются отдельно.

```
entrypoint {
    authorize { secret change-me; period 30s; }
    limit { path /authorize; rps 100; }
    limit {
        path /authorize;
        rps 10;
        key remote_addr;
        key header X-Client;
        key cookie sid;
    }
    tcp 9091;
}
```

## header
По умолчанию: -\
Множественное: да

Опция header позволяет отвечать клиентам пользовательскими headers. Пользовательские headers работают только если авторизация пройдена или метод запроса — OPTIONS.

Пример использования:

```
entrypoint {
    header access-control-allow-headers 'Authorization';
    header access-control-allow-methods POST;
    header access-control-allow-origin *;
    tcp 1111;
}
```

## ttl
По умолчанию: 300\
Множественное: нет\
Возможные значения:
- 0
- {any_number}{any_unit}


Эта опция позволяет задать максимальное время жизни метрик, отправленных методами statsd, pushgateway, graphite или OTLP.
TTL в alligator даёт возможность удалять устаревшие метрики, которые долго не обновлялись.

Нулевое значение отключает функциональность TTL. Это означает, что полученные метрики никогда не удаляются;

Следующая конфигурация демонстрирует использование TTL. Метрики, не обновлявшиеся час, будут удалены.
```
entrypoint {
    ttl 1h;
    tcp 1111;
}
```

Чтобы отключить функциональность TTL:
```
entrypoint {
    ttl 0;
    tcp 1111;
}
```

Другой способ задать TTL для каждого push-запроса — header X-Expire-Time. Например, следующая команда создаёт метрику с TTL 1 day:
```
curl -sS -d "restore_test 1" -H "X-Expire-Time: 1d" 127.0.0.1:1111
```

Подробнее о единицах времени в конфигурации — в [документации](https://github.com/alligatormon/alligator/blob/master/doc/configuration.md).

## read_metric_interval
По умолчанию: 10 (seconds)\
Множественное: нет

Минимальный wall-clock интервал между обновлениями `alligator_session_reads_total` и `alligator_session_read_bytes_total` для stream entrypoints (TCP, TLS и Unix stream servers) при активных подключениях, и для UDP entrypoints **без** metric aggregation lock. Счётчики по-прежнему растут на каждом read или datagram; эта опция только ограничивает, как часто эти series записываются в metric tree. Опущенное или нулевое значение в JSON использует default 10 seconds. UDP listeners с lock по-прежнему сбрасывают через `aggregator_events_metric_add` на каждом datagram.

Plain configuration принимает целое число секунд. JSON entrypoints также принимают string или real value, разбираемые как другие duration fields (см. `mtail_full_export_interval`).


```
entrypoint {
    read_metric_interval 30;
    tcp 1111;
    udp 1111;
}
```


# tcp, tls, udp, unix, unixgram
По умолчанию: -\
Множественное: да

Конфигурация задаёт listen port (или socket) для входящих запросов. Это центральная часть context entrypoint. Любой entrypoint должен иметь хотя бы одну из этих опций для запуска entrypoint.
Alligator обычно слушает tcp port для ответа метриками Prometheus.
Конфигурация UDP обычно используется для метрик statsd, потому что udp — один из поддерживаемых протоколов statsd.
UDP и unix socket также можно использовать для получения stats rsyslog в [impstats](https://github.com/alligatormon/alligator/blob/master/doc/parsers/rsyslog.md).

Например, следующая конфигурация включает TCP- и UDP-порты для приёма метрик StatsD в режимах TCP и UDP:
```
entrypoint {
    tcp 1111;
    udp 1111;
}
```

В следующем примере alligator открывает два порта на INADDR_ANY и ещё один на адресе localhost:
```
entrypoint {
    tcp 1111 80 127.0.0.1:9000;
}
```

Дополнительный пример использования Unix-socket:
```
entrypoint {
        unix /tmp/alligator.sock;
}

system {
        base;
}
```

Для проверки используйте команду:
```
$ curl --unix-socket /tmp/alligator.sock localhost/metrics
context_switches_total 339451
cpu_cores 1
cpu_cores_cgroup 0
cpu_cores_hw 1
cpu_usage_calc_delta_seconds 18446744073.591579
cpu_time_seconds_total {type="idle"} 2053.710000
cpu_time_seconds_total {type="iowait"} 16.770000
cpu_time_seconds_total {type="nice"} 0.000000
cpu_time_seconds_total {type="system"} 21.850000
cpu_time_seconds_total {type="user"} 83.900000
forks_total 4625
interrupts_total 135704
softirq 180882
time_seconds 1724141426
$
```

# allow, deny
По умолчанию: -\
Множественное: да\
Возможные значения:
- {IPv4 address}
- {IPv6 address}
- {IPv4 CIDR}
- {IPv6 CIDR}

Эти опции управляют политиками доступа для ограничений портов Alligator.
Важно: у этой опции есть политика по умолчанию. Если первый аргумент в конфигурации — "allow", политика по умолчанию будет "deny". И наоборот, если первый аргумент — "deny", доступ разрешён всем, кто не в списках "deny".

Следующая конфигурация — пример: доступ к порту 80 только с localhost, доступ к порту 1111 из частных сетей и более сложная политика доступа для порта 1112:
```
entrypoint {
    tcp 80;
    allow 127.0.0.1;
}

entrypoint {
    tcp 1111;
    allow 192.168.0.0/24;
    allow 172.16.0.0/12;
    allow 10.0.0.0/8;
}

entrypoint {
    tcp 1112;
    deny 100.64.0.0/10;
    deny 10.15.20.30;
    deny 127.0.0.2;
    allow 10.0.0.0/8;
}
```

## api
По умолчанию: off\
Множественное: нет\
Возможные значения:
- on
- off

Включает или отключает возможность делать PUT/POST запросы к Alligator API для обновления runtime-конфигурации. Документация API доступна в [документе](https://github.com/alligatormon/alligator/blob/master/doc/api.md)


## tls\_certificate
По умолчанию: -\
Множественное: нет

Задаёт путь к server x509 certificate.

## tls\_key
По умолчанию: -\
Множественное: нет

Задаёт путь к server x509 key.

## tls\_ca
По умолчанию: -\
Множественное: нет

CA bundle для проверки client certificates (mTLS) и валидации OCSP responses.

## tls\_verify / tls\_verify\_client
`tls_verify on` включает peer verification. `tls_verify_client require` дополнительно задаёт `SSL_VERIFY_FAIL_IF_NO_PEER_CERT`. `optional` запрашивает client cert без обязательного наличия.

## tls\_crl / tls\_ocsp
Те же ключи revocation, что у aggregate (`tls_crl`, `tls_crl_scope`, `tls_ocsp`, `tls_ocsp_responder`, `tls_ocsp_proxy`, `tls_ocsp_timeout`, `tls_ocsp_cache_ttl`, `tls_revocation_mode`, `tls_ocsp_fetch`). Используются для mTLS client certificates.

## handler
По умолчанию: prometheus\
Множественное: нет\
Возможные значения:
- prometheus
- rsyslog-impstats
- auditd
- lang
- log
- grok
- mtail
- otlp_grpc

Эта опция задаёт handler, обрабатывающий полученные сообщения.

- **prometheus** (default) — Prometheus pull, pushgateway, statsd и graphite push queries. Также принимает OTLP HTTP `POST /v1/metrics`, `/v1/logs` и `/v1/traces`, включая `Content-Encoding: gzip`.
- **rsyslog-impstats** — метрики Rsyslog impstats. См. [rsyslog](https://github.com/alligatormon/alligator/blob/master/doc/parsers/rsyslog.md).
- **auditd** — строки Linux audit log в формате `key=value`. См. [auditd](https://github.com/alligatormon/alligator/blob/master/doc/parsers/auditd.md).
- **lang** — пользовательская обработка через внешние lang modules. Требует опцию `lang`. См. [lang](https://github.com/alligatormon/alligator/blob/master/doc/lang.md).
- **log** — только доставка логов: без парсинга метрик. Входящие байты пересылаются через `log_channel_raw` (см. [configuration — raw stream passthrough](https://github.com/alligatormon/alligator/blob/master/doc/configuration.md#raw-stream-passthrough-log_channel_raw)). Сочетайте с `log_channel_raw` на file/socket transports.
- **grok** — парсит stream именованным [grok](https://github.com/alligatormon/alligator/blob/master/doc/grok.md) context. Требует опцию `grok`.
- **mtail** — парсит stream именованной [mtail](https://github.com/alligatormon/alligator/blob/master/doc/mtail/README.md) program. Требует опцию `mtail`.
- **otlp_grpc** — приём OTLP/gRPC для metrics, logs и traces на отдельном HTTP/2 порту. Cleartext использует prior knowledge; TLS требует ALPN `h2`. Этот handler не обслуживает Prometheus scrape и HTTP `/v1/*`. См. [приём метрик — OTLP/gRPC](metric-receive.md#otlpgrpc).


## grpc_max_recv
По умолчанию: 4m\
Множественное: нет

Максимальный размер сжатого gRPC message на `handler otlp_grpc`. Принимает число байт или суффикс `k` / `m`. Слишком большой payload отвечает `grpc-status: 8`.


## grpc_max_inflate
По умолчанию: 16m\
Множественное: нет

Максимальный размер распакованного gzip gRPC message на `handler otlp_grpc`. Принимает число байт или суффикс `k` / `m`. HTTP OTLP gzip ingest использует те же лимиты 4 МиБ / 16 МиБ.


## grok
По умолчанию: -\
Множественное: нет

Имя grok context для использования при `handler grok`. Grok contexts задаются в top-level блоке [grok](https://github.com/alligatormon/alligator/blob/master/doc/grok.md).


## mtail
По умолчанию: -\
Множественное: нет

Имя mtail program для использования при `handler mtail`. Programs задаются в top-level блоке [mtail](https://github.com/alligatormon/alligator/blob/master/doc/mtail/configuration.md).


## mtail_full_export_interval
По умолчанию: 60s\
Множественное: нет

Минимальный интервал между полными export всех mtail variables при `handler mtail`. См. [mtail configuration](https://github.com/alligatormon/alligator/blob/master/doc/mtail/configuration.md#mtail_full_export_interval).


## namespace
По умолчанию: -\
Множественное: нет

Назначает метрики этого entrypoint в именованное пространство имён. См. [namespace](https://github.com/alligatormon/alligator/blob/master/doc/namespace.md).


## http_keepalive
По умолчанию: on (JSON entrypoints)\
Множественное: нет

Включает HTTP keep-alive для stream entrypoints, говорящих HTTP.


## http_idle_timeout
По умолчанию: 75s\
Множественное: нет

Idle timeout для HTTP keep-alive подключений на stream entrypoints.


## lang
По умолчанию: -\
Множественное: нет

Опция [lang](https://github.com/alligatormon/alligator/blob/master/doc/lang.md) задаёт context, обрабатывающий полученный body пользовательскими функциями через внешние модули.


## pingloop
По умолчанию: 0\
Множественное: нет\
Возможные значения:
- {number}

Pingloop позволяет blackbox handler'у пинговать ресурс более одного раза. Gauge последнего залпа `alligator_icmp_replies` / `alligator_icmp_losses` перезаписываются каждый запуск; `alligator_icmp_replies_total`, `alligator_icmp_losses_total` и `alligator_icmp_echoes_total` копятся.


## metric_aggregation
По умолчанию: off\
Множественное: нет\
Возможные значения:
- off
- count

Эта опция позволяет считать counter и histogram метрики внутри Alligator вместо замены при push метрики протоколом pushgateway. Открывает интерфейс prom-aggregation-gateway. Graphite и statsd не могут задать это, так как уже поддерживают подсчёт метрик внутри протокола.


## format
По умолчанию: openmetrics\
Множественное: нет\
Возможные значения:
- openmetrics
- prometheus

Выбирает text exposition format, возвращаемый **prometheus** handler на GET scrape requests. По умолчанию Alligator отдаёт [OpenMetrics](https://openmetrics.io/) text (`Content-Type: application/openmetrics-text`) с завершающей строкой `# EOF`. Задайте `format prometheus` для классического Prometheus text format (`Content-Type: text/plain`).

Query parameters по-прежнему переопределяют эту настройку для отдельных запросов: `?format=prometheus`, `?format=openmetrics`, `?openmetrics=0` или `?openmetrics=1`.

Пример для Prometheus-compatible scrapers, ожидающих legacy format:

```
entrypoint {
    format prometheus;
    tcp 9100;
}
```


## cluster
По умолчанию: -\
Множественное: нет

Задаёт имя cluster для приёма метрик. Подробнее о cluster — в документации [cluster](https://github.com/alligatormon/alligator/blob/master/doc/cluster.md).

## instance
По умолчанию: -\
Множественное: нет\

Задаёт имя текущего instance cluster для приёма метрик. Подробнее о cluster — в документации [cluster](https://github.com/alligatormon/alligator/blob/master/doc/cluster.md).


## threads
По умолчанию: 0\
Множественное: нет\

Задаёт число потоков, работающих в этом entrypoint.

## add_labels
По умолчанию: -\
Множественное: да

Используйте `add_label <name>:<value>;` внутри `entrypoint`, чтобы добавить labels на этом endpoint.

- **Prometheus / OpenMetrics pull** (`GET /`): labels добавляются на scrape на проводе. Сохранённые series не меняются.
- **Push handlers** (statsd/graphite/pushgateway): тот же hash сливается на ingest, поэтому сохранённые series включают labels.

Несколько директив `add_label` сливаются в один объект в JSON config output. Labels коллектора побеждают, если ключ уже есть.

Следующая конфигурация — пример добавления labels для метрик, полученных на порту 80:
```
entrypoint {
    tcp 80;
    allow 127.0.0.1;
    add_label received:statsd;
    add_label server:alligator;
}
```

## metric_filter
По умолчанию: - (принимать все)\
Множественное: да (one-liner'ы `metric_include` / `metric_exclude` / `metric_include_label` / `metric_exclude_label`)

Фильтр метрик на ingest (statsd / Graphite / pushgateway / OpenMetrics / OTLP push и все пути `metric_add*` / `metric_update*` на этом context) **до** merge `add_label` и `metricstransform`. Те же правила на aggregate scrape, если заданы на элементе aggregate. Matching — **whole-sample**: совпадение `exclude_label` отбрасывает весь sample (включая OTLP — раньше отклонённый label пропускался, а sample продолжал приниматься; per-label skip намеренно унифицирован в whole-sample drop).

Семантика (порядок; exclude побеждает):

1. Нет `metric_filter` / пустые или все невалидные правила → принимать все. Невалидное регулярное выражение пропускается при компиляции (WARN); если валидных не осталось — фильтр очищается.
2. **Name include**: если есть `include` → имя должно совпасть ≥1.
3. **Label include**: если есть `include_label` → sample должен совпасть ≥1 (label присутствует; если у правила есть value — value должен совпасть `strict`/`regexp`; без value или пустая строка ≡ любое значение этого label name).
4. **Name exclude**: совпадение с `exclude` → drop.
5. **Label exclude**: любой label sample совпал с любым `exclude_label` → drop.
6. `match_type`: `strict` или `regexp` / `regex`, как у [`metricstransform`](#metricstransform). Без `match_type` — `strict`. Неизвестные значения — как `strict` (WARN). NULL / пустые sample labels → label include падает, если правила есть; label exclude — no-op.

Системные метрики не фильтруются, пока опция явно не задана на system-контексте. Outbound / action — вне scope. Legacy entrypoint `reject` удалён: JSON-ключ `reject` или plain-ключевое слово `reject` игнорируется с WARN — мигрируйте на `exclude_label`. Labels из URI pushgateway больше не обрывают весь URI при reject; фильтрация — per-sample на `metric_add` / `metric_update`.

**Острый край:** include-only на entrypoint также применяется к `alligator_session_*` / другим `alligator_*` через этот carg. Если session-метрики нужны — включайте их в include (или exclude-only). Автоисключения `alligator_*` нет.

**Порядок в plain config:** побеждает первое определение `metric_filter` на construct.

- Native-блок `metric_filter { ... }` или JSON создаёт фильтр. Последующие блоки/JSON игнорируются (WARN).
- One-liner'ы `metric_include` / `metric_exclude` / `metric_include_label` / `metric_exclude_label` **дописывают** правила или **создают** фильтр.
- Если one-liner'ы идут **раньше** блока `metric_filter { ... }`, блок **игнорируется** (first wins, WARN).

Рекомендуется: сначала блок (опциональные one-liner'ы после), только one-liner'ы, или только блок.

Блок:
```
entrypoint {
    tcp 9091;
    metric_filter {
        include ^app_.*$ match_type regexp;
        exclude go_gc_duration_seconds match_type strict;
        exclude_label http_response_code 404 match_type strict;
        exclude_label name bot;
        exclude_label role;
        include_label env prod match_type strict;
    };
}
```

Только one-liner'ы:
```
entrypoint {
    tcp 9091;
    metric_include ^app_.*$ match_type regexp;
    metric_exclude go_gc_duration_seconds match_type strict;
    metric_exclude_label http_response_code 404 match_type strict;
    metric_include_label env prod;
}
```

JSON:
```json
"metric_filter": {
  "include": [{"metric": "^app_.*$", "match_type": "regexp"}],
  "exclude": [{"metric": "go_.*", "match_type": "regexp"}],
  "exclude_label": [
    {"label": "http_response_code", "value": "404", "match_type": "strict"},
    {"label": "name", "value": "bot"},
    {"label": "role"}
  ],
  "include_label": [
    {"label": "env", "value": "prod", "match_type": "strict"}
  ]
}
```

## metricstransform
По умолчанию: -\
Множественное: нет

`metricstransform` переписывает **ключи и/или значения labels**.

- **Push handlers**: на ingest; переписанные labels сохраняются.
- **Prometheus / OpenMetrics pull**: на scrape по сохранённым labels (export rewrite). Matching использует сохранённое имя метрики **или** переписанное export-имя, как у [actions](https://github.com/alligatormon/alligator/blob/master/doc/action.md#matching-metric-names-include-metric-metric-regex).

Значение — OTel-collector-like JSON object (или array) с правилами `transforms`, `operations` и `value_actions`. JSON может также использовать `new_label` или `label_key_actions` на каждой operation для переименования ключей (см. [action.md § metricstransform](https://github.com/alligatormon/alligator/blob/master/doc/action.md#metricstransform)); native plain block поддерживает `new_label`, но не `label_key_actions` (для regex-based key edits используйте JSON).

В plain config укажите либо **JSON string**, либо **native block** (см. [action.md § metricstransform](https://github.com/alligatormon/alligator/blob/master/doc/action.md#metricstransform) для keyword grammar; здесь то же самое). Native block может следовать за другими keywords на той же конструкции без точки с запятой перед `metricstransform` (те же chaining rules, что у [actions](https://github.com/alligatormon/alligator/blob/master/doc/action.md#metricstransform) и [aggregates](https://github.com/alligatormon/alligator/blob/master/doc/aggregate.md#metricstransform)).

Пример с JSON string (переписать `instance` в host-only value):
```
entrypoint {
    tcp 1111;
    handler prometheus;
    metricstransform '{"transforms":[{"include":"^.*$","match_type":"regexp","operations":[{"action":"update_label","label":"instance","value_actions":[{"regex":"^([^:]+):?.*$","replacement":"$1"}]}]}]}';
}
```

То же правило как native block:
```
entrypoint {
    tcp 1111;
    handler prometheus;
    metricstransform {
        include ^.*$ match_type regexp label instance regex '^([^:]+):?.*$' replacement '$1';
    };
}
```

## metric_name_transform_pattern / metric_name_transform_replacement
По умолчанию: -\
Множественное: нет

Regex-перепись **имён метрик на Prometheus/OpenMetrics scrape** (`GET /`). Сохранённые имена не меняются (PromQL по-прежнему использует исходные имена). Заголовки `# HELP` / `# TYPE` используют export-имя; type metadata берётся из сохранённого имени, если у export-имени нет family record.

Та же семантика `$1`, что у [action](https://github.com/alligatormon/alligator/blob/master/doc/action.md) name transform.

```
entrypoint {
    handler prometheus;
    tcp 1111;
    add_label env:prod;
    metric_name_transform_pattern ^x509_cert_(.*)$;
    metric_name_transform_replacement cert_$1;
    metricstransform {
        include ^.*$ match_type regexp label instance regex '^([^:]+):?.*$' replacement '$1';
    };
}
```

## mapping
По умолчанию: -\
Множественное: да

Mapping включает поддержку функций агрегации и relabeling для push-протоколов statsd и graphite.
Пока единственный поддерживаемый метод matching — 'glob'.

## template
Задаёт template.

## name
Задаёт новое имя метрики.

## label
Задаёт новые labels.

## match
Задаёт опции для matching и split метрики с template.

## bucket
Включает разделение входных метрик на несколько buckets.

## le
Включает разделение входных метрик на несколько LE buckets.

## quantile
Включает расчёт quantiles по значениям метрик.

Размер кольца выводится из точности квантиля (`0.9` → 10, `0.90` → 100, `0.900` → 1000, `0.9000` → 10000). Опциональные per-mapping `percentile_buffer_min` / `percentile_calc_every` перекрывают одноимённые global; если в mapping не заданы — берутся global. `percentile_buffer_min` поднимает размер без смены label `quantile=` (только нижняя граница; более точные спецификации не уменьшаются). `percentile_calc_every` ограничивает частоту snapshot+heapsort (collect и sort — разные буферы).

`quantile_window` (секунды или длительность вроде `60s`) считает квантиль только по сэмплам внутри окна. `0` или отсутствие — прежнее кольцо по числу сэмплов. Фактическое окно — `min(quantile_window, размер_кольца / частота_вставок)`: если кольцо оборачивается раньше, окно короче заданного. Вставки пересчитывают квантиль не чаще раза в секунду (`percentile_calc_every` не применяется), а expire sweep обновляет все оконные серии, поэтому сэмпл, вышедший из окна, пропадает примерно за один тик в 10 с. `quantile_window_empty`: `delete` (по умолчанию) удаляет серию `*_quantile` на этом sweep; `zero` продолжает отдавать `0`, пока жива исходная метрика. `zero` не выбран по умолчанию, потому что латентность 0 читается как «быстро». Оба параметра принимаются глобально и в `mapping` (не задано в mapping → global). Неизвестная политика или длительность даёт предупреждение и откатывается к `delete` или `0`.

Пример использования statsd mapping:
```
entrypoint {
        udp 127.0.0.1:8125;
        tcp 8125;
        mapping {
                template test1.*.test2.*;
                name "$1"_"$2";
                label label_name_"$1" "$2"_key;
                buckets 100 200 300;
                match glob;
        }
        mapping {
                template test2.*.test3.*;
                name "$1"_"$2";
                label label_name_"$1" "$2"_key;
                le 100 200 300;
                match glob;
        }
        mapping {
                template test3.*.test4.*;
                name "$1"_"$2";
                label label_name_"$1" "$2"_key;
                quantiles 0.999 0.95 0.9;
                percentile_buffer_min 1000;
                percentile_calc_every 100;
                match glob;
        }
}
```
