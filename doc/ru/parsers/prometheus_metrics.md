**Language / Язык:** [English](../../parsers/prometheus_metrics.md) | [Русский](prometheus_metrics.md)

## OpenMetrics / Prometheus metrics

Собирает любой HTTP(S), file, команду `exec://` или другой transport, который отдаёт Prometheus text или OpenMetrics.

### Connection URL

Любой transport агрегатора с телом ответа, обычно:

```
http://host/metrics
https://host/metrics
file:///path/to/metrics.txt
exec:///usr/local/libexec/app-metrics.sh
kafka://127.0.0.1:9092/prom-text?group.id=alligator-prom
```

Потребление топика Kafka (OpenMetrics-текст в топике): см. [kafka_logs.md](kafka_logs.md).
### Пример

```
aggregate {
    prometheus_metrics http://localhost/metrics;
}
```

HashiCorp Vault (отдельного handler нет — тот же Prometheus parser, токен через `env=`):

```
aggregate {
    prometheus_metrics http://127.0.0.1:8200/v1/sys/metrics?format=prometheus
        env=X-Vault-Token:${VAULT_TOKEN};
}
```

Подробности: [vault.md](vault.md).

OpenClaw Gateway (нативный Prometheus, bearer через `env=`; не открывайте публичный `/metrics`):

```
aggregate {
    prometheus_metrics http://127.0.0.1:18789/api/diagnostics/prometheus
        'env=Authorization:Bearer ${OPENCLAW_GATEWAY_TOKEN}';
}
```

Отдавайте scrape через `entrypoint` Alligator, чтобы scraper'ы не хранили Gateway operator token. `auth` на `entrypoint` опционален (без `auth bearer` порт открыт для scrape; при необходимости добавьте `auth` / TLS / `allow`/`deny`). Метрики сессий/cron/workspace с диска — отдельный handler [`openclaw`](openclaw.md).

JMX брокера Kafka через sidecar [jmx_exporter](https://github.com/prometheus/jmx_exporter) (метрики JVM/request; offset партиций и lag consumer — парсер `kafka`, [kafka.md](kafka.md)):

```
aggregate {
    kafka kafka://127.0.0.1:9092;
    prometheus_metrics http://127.0.0.1:5556/metrics;
}
```

Из файла (опционально state / notify для filetailer):

```
aggregate {
    prometheus_metrics file:///var/run/keepalived_time_state state=save notify=true;
}
```

### Скрипты, которые печатают метрики (`exec://`)

Этот способ подходит, когда локальный скрипт уже печатает Prometheus text или OpenMetrics в stdout. `prometheus_metrics` запускает команду, читает stdout и сохраняет series как они написаны.

Команда сбора — текст после `exec://`. URL с пробелами заключайте в кавычки. Длина команды ограничена 231 байтом; более длинную команду положите в файл скрипта и укажите этот файл в URL.

```
aggregate {
    prometheus_metrics 'exec:///usr/local/libexec/app-metrics.sh' timeout=5s period=15s;
}
```

Пример скрипта:

```
#!/bin/sh
printf '%s\n' '# HELP app_queue_depth Jobs waiting in the local queue.'
printf '%s\n' '# TYPE app_queue_depth gauge'
printf 'app_queue_depth %s\n' "$(cat /var/run/app/queue.depth)"
```

Лучше указывать абсолютный путь. У сервиса Alligator часто короткий `PATH`, а скрипт выполняется от пользователя Alligator. Этот пользователь должен иметь право запускать скрипт и читать файлы, которые скрипт открывает.

Переменные окружения задаются тем же синтаксисом `env=NAME:value`. Первое двоеточие отделяет имя от значения:

```
aggregate {
    prometheus_metrics 'exec:///usr/local/libexec/app-metrics.sh' env=APP_QUEUE:main;
}
```

Alligator запускает глобальный `process_shell` (по умолчанию `/bin/sh`) как `process_shell -s` и передаёт команду в stdin shell. stderr отбрасывается, поэтому метрики печатайте в stdout.

Ненулевой код выхода всё равно разбирает stdout, собранный за этот запуск. Каждый запуск также экспортирует `alligator_process_exit_status` и `alligator_process_term_signal` с labels команды, `proto="shell"`, `type="aggregator"` и `parser="prometheus_metrics"`.

`timeout` по умолчанию 5s. По истечении timeout Alligator разбирает уже собранный stdout и посылает `SIGTERM`. Увеличьте `timeout`, если скрипту нужно больше времени.

Без `period` команда повторяется по `aggregate_period` (по умолчанию 10s). `period` задаёт отдельный интервал для этой цели.

Локальная конфигурация может использовать `exec://`. Удалённые источники (HTTP API, etcd, Consul, аннотации Kubernetes) принимают `exec` только если локальный файл конфигурации добавляет `exec` в [`url_scheme_allow`](../configuration.md#url_scheme_allow). Команда сбора — URL `exec://`; см. [`script`](../aggregate.md#script) на странице aggregate.

### Metrics

Имена метрик и labels берутся из текста exposition как у exporter (passthrough в хранилище Alligator).
