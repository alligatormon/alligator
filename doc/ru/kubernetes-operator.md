**Language / Язык:** [English](../kubernetes-operator.md) | [Русский](kubernetes-operator.md)

# Kubernetes operator (native)

Alligator включает in-process Kubernetes operator через aggregate parser `kubernetes_operator`.

## Возможности

- **Watch API** с `timeoutSeconds=3600` (автоматически переподключается после server timeout)
- **Label selector** `alligator.io/enabled=true` в API list/watch (быстрее, чем полный LIST pod по кластеру)
- Метка pod `alligator.io/enabled: "true"` или аннотация `alligator/scrape` для opt-in
- Обнаружение по аннотациям pod (порт `alligator/<port>-{handler,proto,path}`)
- **Node-local** scraping, когда задан `NODE_NAME` или `node_local=on` (явный `node_local=off` важнее `NODE_NAME`)
- Фильтр namespace через query-параметр URL `namespace=` или JSON-массив `namespaces`
- Reconcile target со стабильными ключами (`k8s:namespace:uid:container:port`) и удалением устаревших target
- In-cluster инъекция ServiceAccount token для вызовов API
- **sharedlock** для кластерных aggregate, таких как `kubernetes_ingress`

## Метки pod

Scrape-нагрузки должны иметь:

```yaml
metadata:
  labels:
    alligator.io/enabled: "true"
  annotations:
    alligator/scrape: "true"
    alligator/http-handler: "prometheus"
    alligator/http-proto: "http"
    alligator/http-path: "/metrics"
```

`alligator/<port>-proto` — `http` или `https`. `exec` отклоняется. Собранный scrape URL должен пройти [`url_scheme_allow`](configuration.md#url_scheme_allow). В Helm chart `config.entrypoint.api` по умолчанию **выключен**.

Метка обязательна: list/watch всегда идёт с `labelSelector=alligator.io/enabled=true`, поэтому под только с аннотацией `alligator/scrape` API не вернёт. Аннотации портов по-прежнему обязательны.

## Конфигурация

Plain config:

```
aggregate {
  kubernetes_operator https://kubernetes.default.svc/?node_local=on&namespace=mail;
}
```

JSON API:

```json
{
  "aggregate": [{
    "handler": "kubernetes_operator",
    "url": "https://kubernetes.default.svc/",
    "node_local": true,
    "watch": true,
    "namespaces": ["mail", "prod"]
  }]
}
```

Watch включается автоматически in-cluster (при наличии ServiceAccount token). Отключите через `watch=off` в query URL, JSON `"watch": false` или `ALLIGATOR_K8S_WATCH=off`.

Ограничения watch: уже открытый стрим не останавливается и не перецеливается при
следующем применении конфига — `watch=off` и изменения `namespaces` / `node_local`
полностью действуют только после перезапуска пода. Пока стрим жив, опрос списков
подавлен, поэтому watch, отклонённый API-сервером (например, из-за нехватки RBAC),
сам на списки не переключается; в этом случае задайте `watch=off` явно.

## DaemonSet + Helm

См. [deploy/charts/alligator/README.md](../../deploy/charts/alligator/README.md).

## Отправка в OTLP

Prometheus для режима оператора не обязателен: включите `otlp.enabled` в чарте, и
DaemonSet начнёт отправлять внутреннее хранилище метрик (`scheduler` + `action`,
`datasource internal`) в OTLP-эндпоинт, включая всё, что собрал оператор. Это режим для
кластеров без in-cluster Prometheus и без CRD `monitoring.coreos.com`.

```yaml
otlp:
  enabled: true
  url: https://collector.example:9443/api/v1/otlp/v1/metrics
  metricNamePrefix: alligator
  tls:
    secretName: common-certs
```

Собранные таргеты уже несут `alligator_instance` (FQDN пода из `ALLIGATOR_INSTANCE`),
поэтому серии разных нод различимы и после экспорта. Клиентский TLS у actions по
умолчанию `tls_verify off`; чтобы проверять сертификат коллектора, задайте
`otlp.tls.verify: "on"` и `otlp.tls.ca`.

Те же блоки можно написать руками:

```
scheduler {
  name sched-otlp;
  period 45s;
  datasource internal;
  action to-otlp;
  expr '{__name__!~"^(go_|process_|scrape_|promhttp\\.)"}';
}

action {
  name to-otlp;
  serializer otlp_protobuf;
  expr https://collector.example:9443/api/v1/otlp/v1/metrics;
  tls_certificate /secrets/tls.crt;
  tls_key /secrets/tls.key;
}
```

## Обратная совместимость

`kubernetes_endpoint` по-прежнему доступен и теперь также использует node-local фильтрацию при наличии `NODE_NAME`, с reconcile target.
