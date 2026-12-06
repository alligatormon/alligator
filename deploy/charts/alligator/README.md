# Alligator Helm chart

Install native Kubernetes operator mode as a DaemonSet:

```bash
helm install alligator ./deploy/charts/alligator -n monitoring --create-namespace
```

Upgrade:

```bash
helm upgrade alligator ./deploy/charts/alligator -n monitoring -f my-values.yaml
```

## Highlights

- **DaemonSet**: one collector pod per node
- **node-local scraping**: `kubernetes_operator` with `fieldSelector=spec.nodeName=...`
- **sharedlock cluster**: optional dynamic peer discovery via headless Service Endpoints
- **ConfigMap bootstrap**: rendered from `values.yaml`; DaemonSet rolls on checksum change

## Key values

| Value | Description |
|-------|-------------|
| `config.entrypoint.api` | Enable runtime config API (`/api/v1/`). **Off by default** — turn on only with `allowCidrs` and/or auth |
| `config.entrypoint.allowCidrs` | Peer ACL for the entrypoint (empty = allow all when no tree is set) |
| `operator.enabled` | Enable `kubernetes_operator` aggregate |
| `operator.nodeLocal` | Scrape only pods on the same node |
| `operator.namespaces` | Limit to namespaces (empty = all allowed by RBAC) |
| `cluster.enabled` | Enable sharedlock cluster block |
| `cluster.dynamicPeers` | Discover peers from headless Service Endpoints |
| `otlp.enabled` | Push collected metrics to an OTLP endpoint (`scheduler` + `action`, `datasource internal`) |
| `otlp.url` | OTLP endpoint, e.g. `https://collector:9443/api/v1/otlp/v1/metrics` |
| `otlp.serializer` | `otlp_protobuf` (default), `otlp` (JSON), `otlp_grpc`, `openmetrics` |
| `otlp.tls.*` | Client cert/key/CA and `tls_verify`; `secretName` mounts an existing Secret at `mountPath` |
| `daemonset.command` | Override container command (needed for images whose ENTRYPOINT ignores `args`) |
| `extraEnv` / `extraVolumes` / `extraVolumeMounts` | Escape hatches for image-specific settings |
| `serviceMonitor.enabled` | Create Prometheus PodMonitor |

## Images and the ENTRYPOINT trap

The chart passes `args: [/etc/alligator]`, i.e. the rendered ConfigMap is authoritative. Images built with a **shell-form** ENTRYPOINT (`ENTRYPOINT /usr/bin/alligator`) collapse to `/bin/sh -c /usr/bin/alligator` and silently ignore `args` — the collector then starts with its own default config and the operator never runs. That is the case for the published Docker Hub image.

The chart therefore defaults to an explicit command:

```yaml
daemonset:
  command:
    - /usr/bin/alligator
```

Set `daemonset.command: []` only if you intentionally use an image wrapper that generates its own config (e.g. `ALLIGATOR_CONFIG_FROM_ENV=1` plus `extraEnv`); then the ConfigMap is not used.

A mirror image works the same way:

```yaml
image:
  repository: alligatormon/alligator
  tag: "2.3.0"
```

## OTLP push (clusters without in-cluster Prometheus)

The Prometheus path assumes something scrapes the headless Service. Where there is no in-cluster Prometheus (or no `monitoring.coreos.com` CRDs), push instead: the `scheduler` exports the internal metric store — including everything the operator just scraped — to an OTLP endpoint.

```yaml
otlp:
  enabled: true
  url: https://collector.example:9443/api/v1/otlp/v1/metrics
  period: 45s
  serializer: otlp_protobuf
  metricNamePrefix: alligator
  tls:
    secretName: common-certs     # tls.crt / tls.key in the Secret
    verify: "off"                # omit to keep the client default (off for actions, see docs)
  addLabels:
    hostname: alligator-k8s
```

Every target the operator builds already carries `alligator_instance` (pod FQDN from `ALLIGATOR_INSTANCE`), which survives export to OTLP attributes — that is how per-node series stay distinguishable. Disable `serviceMonitor` and the PodMonitor when nothing scrapes the Service.

## Scraped workloads (label + annotations + ports)

The operator **watch/list** only requests pods with label `alligator.io/enabled=true` (fewer objects from the API). Every workload you want scraped must carry that label — the `alligator/scrape` annotation alone is **not** enough, because such pods never match the API label selector.

### Why both `spec.containers[].ports` and annotations?

This is not Helm-specific; it matches how the in-process operator has always worked:

| Source | Role |
|--------|------|
| **Pod spec** `containers[].ports[]` | Declares which ports exist, their **names**, and **`containerPort`** numbers. The operator builds scrape URLs as `{proto}://{podIP}:{containerPort}{path}` only for ports listed here. |
| **Annotations** `alligator/<port-name>-{handler,proto,path}` | Alligator-specific scrape settings Kubernetes does not model: parser/handler, HTTP(S), metrics path. The `<port-name>` segment must equal the port **`name`** in the pod spec (e.g. port `name: metrics` → `alligator/metrics-handler`). |

So the port block is not “optional metadata” — without a named port in the spec there is no container port to connect to. Annotations alone cannot invent a port number.

Opt-in (at least one):

- **Label** `alligator.io/enabled: "true"` — recommended; also satisfies the API label selector.
- **Annotation** `alligator/scrape: "true"` — still supported if you cannot add the label.

Example (port name `metrics` → annotations `alligator/metrics-*`):

```yaml
metadata:
  labels:
    alligator.io/enabled: "true"
  annotations:
    alligator/scrape: "true"
    alligator/metrics-handler: prometheus_metrics
    alligator/metrics-proto: http
    alligator/metrics-path: /metrics
spec:
  containers:
    - name: app
      ports:
        - name: metrics          # must match the prefix in alligator/metrics-*
          containerPort: 8080
```

Multiple ports: add one `ports[]` entry per port and a matching `alligator/<that-port-name>-{handler,proto,path}` set.

## Prometheus

Scrape **each** Alligator pod (PodMonitor), not a load-balanced Service.
