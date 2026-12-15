# Kubernetes operator (native)

Alligator includes an in-process Kubernetes operator via the `kubernetes_operator` aggregate parser.

## Features

- **Watch API** with `timeoutSeconds=3600` (reconnects automatically after server timeout)
- **Label selector** `alligator.io/enabled=true` on API list/watch (faster than full-cluster pod LIST)
- Pod label `alligator.io/enabled: "true"` or annotation `alligator/scrape` for opt-in
- Pod annotation discovery (port `alligator/<port>-{handler,proto,path}`)
- **Node-local** scraping when `NODE_NAME` is set or `node_local=on` (an explicit `node_local=off` wins over `NODE_NAME`)
- Namespace filter via `namespace=` URL query or JSON `namespaces` array
- Target reconcile with stable keys (`k8s:namespace:uid:container:port`) and stale target removal
- In-cluster ServiceAccount token injection for API calls
- **sharedlock** for cluster-wide aggregates such as `kubernetes_ingress`

## Pod labels

Scraped workloads should carry:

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

`alligator/<port>-proto` is `http` or `https`. `exec` is rejected. The scrape URL alligator builds must pass [`url_scheme_allow`](configuration.md#url_scheme_allow). The Helm chart leaves `config.entrypoint.api` **off** by default.

The label is mandatory: list/watch always sends `labelSelector=alligator.io/enabled=true`, so a pod that only has the `alligator/scrape` annotation is never returned by the API. Port annotations are still required.

## Configuration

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

Watch is enabled automatically in-cluster (ServiceAccount token present). Disable with `watch=off` in the URL query, JSON `"watch": false`, or `ALLIGATOR_K8S_WATCH=off`.

Watch limitations: an already open stream is not stopped or re-targeted by a later
config apply — `watch=off` and changes to `namespaces` / `node_local` take full effect
only after the pod restarts. While the stream is alive, list polling is suppressed, so
a watch that is rejected by the API server (e.g. missing RBAC) does not fall back to
lists on its own; set `watch=off` explicitly in that case.

## DaemonSet + Helm

See [deploy/charts/alligator/README.md](../deploy/charts/alligator/README.md).

## OTLP push

Operator mode does not require Prometheus: set `otlp.enabled` in the chart and the
DaemonSet pushes the internal metric store (`scheduler` + `action`, `datasource internal`)
to an OTLP endpoint, including every target the operator scraped. This is the mode for
clusters without an in-cluster Prometheus / `monitoring.coreos.com` CRDs.

```yaml
otlp:
  enabled: true
  url: https://collector.example:9443/api/v1/otlp/v1/metrics
  metricNamePrefix: alligator
  tls:
    secretName: common-certs
```

Scraped targets already carry `alligator_instance` (pod FQDN from `ALLIGATOR_INSTANCE`),
so per-node series stay distinguishable after export. Client TLS default for actions is
`tls_verify off`; set `otlp.tls.verify: "on"` and `otlp.tls.ca` to verify the collector.

The same blocks can be written by hand:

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

## Backward compatibility

`kubernetes_endpoint` remains available and now also uses node-local filtering when `NODE_NAME` is present, with target reconcile.
