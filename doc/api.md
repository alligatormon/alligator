# API

**Language / Язык:** [English](api.md) | [Русский](ru/api.md)

JSON configuration mirrors plain-text blocks. Directive descriptions live in the topic docs linked from [configuration.md](configuration.md).

## HTTP endpoints

These paths are served on any HTTP/TLS/unix entrypoint (the router does not require `handler prometheus`):

| Path | Method | Purpose |
|------|--------|---------|
| `/` or `/metrics` | GET | Prometheus or OpenMetrics export (`format` on entrypoint, or `?format=` / `?namespace=`) |
| `/conf` | GET | Full running configuration as JSON (same shape as below) |
| `/json?query=…` | GET | Internal metric query (PromQL subset) as JSON |
| `/dsv?query=…` | GET | Same query as DSV (`delimiter` optional, default `\|`) |
| `/probe?module=…&target=…` | GET | On-demand blackbox probe (requires `probe { … }` blocks; see [probe.md](probe.md)) |
| `/stats` | GET | Internal statistics |
| `/ready` | GET | Readiness probe (empty 200) |
| `/labels_cache` | GET | Label cache dump (`?namespace=` optional) |
| `/resolver` | GET | Resolver cache as JSON |
| `/oplog` | GET | Cluster oplog |
| `/sharedlock` | GET | Cluster shared-lock state |
| `/api/v1/…` | GET, PUT, POST, DELETE | Runtime config API when `api on` on the entrypoint |
| `/authorize` | GET | Mint the time-based authorize secret when `authorize` is configured. This path does not require the secret itself. See [entrypoint.md](entrypoint.md#authorize) |

Example — export current config for Consul/Etcd templates:

```
curl -s http://127.0.0.1:1111/conf
```

There is no CLI flag to dump configuration; `-l` sets log level only.

## JSON configuration schema

```
{
  "log_level": "<level>",
  "ttl": "<time>",
  "entrypoint": [
    {
      "log_level": "<level>",
      "return": "[empty|on]"
    },
    {
      "metric_filter": {
        "include": [{"metric": "<name|regex>", "match_type": "strict|regexp"}],
        "exclude": [{"metric": "<name|regex>", "match_type": "strict|regexp"}],
        "exclude_label": [{"label": "<name>", "value": "<optional>", "match_type": "strict|regexp"}],
        "include_label": [{"label": "<name>", "value": "<optional>", "match_type": "strict|regexp"}]
      },
      "auth": [
        {
          "type": "<basic|bearer|other>",
          "data": "<user:password|token|secret>"
        }
      ],
      "auth_header": "<header_name>",
      "satisfy": "[any|all]",
      "authorize": {
        "secret": "<master>",
        "period": 10,
        "set": "[cookie|header|json]",
        "validate": "[cookie|header]",
        "cookie_name": "alligator_auth",
        "header_name": "X-Alligator-Auth",
        "bind": [
          {"type": "remote_addr"},
          {"type": "header", "name": "X-Client"},
          {"type": "cookie", "name": "sid"}
        ]
      },
      "limit": [
        {"path": "/authorize", "rps": 100},
        {"path": "/authorize", "rps": 10, "key": ["remote_addr", "header:X-Client", "cookie:sid"]}
      ],
      "env": {
        "<name>": "<value>"
      },
      "ttl": 0,
      "tcp": [
        "<port>",
        "<addr>:<port>"
      ],
      "udp": [
        "<port>"
      ],
      "unixgram": [
        "<path/to/socket>"
      ],
      "unix": [
        "<path/to/socket>"
      ],
      "allow": [
        "<CIDR>"
      ],
      "deny": [
        "<CIDR>"
      ],
      "api": "[on|off]",
      "handler": "<handler>"
    },
    {
      "pingloop": "<number>",
      "metric_aggregation": "[off|count]",
      "cluster": "<cluster_name>",
      "instance": "<instance_name>",
      "lang": "<lang>",
      "mapping": [
        {
          "template": "<template>",
          "name": "<name>",
          "buckets": [
            0.0,
            1.0,
            0.0,
            2.0,
            0.0,
            0.0,
            0.0
          ],
          "le": [
            0.0,
            1.0,
            0.0,
            2.0,
            0.0,
            0.0,
            0.0
          ],
          "quantiles": [
            0.0,
            1.0,
            0.0,
            2.0,
            0.0,
            0.0,
            0.0
          ],
          "match": "[glob]",
          "label": {
            "<label_name>": "<label_value>"
          }
        }
      ]
    }
  ],
  "resolver": [
    "<server1>",
    "...",
    "<serverN>"
  ],
  "system": {
    "base": {},
    "disk": {},
    "network": {},
    "ethtool": {},
    "wifi": {},
    "wireguard": {},
    "process": [
      "[nginx]",
      "[bash]",
      "[/[bash]*/]"
    ],
    "services": [
      "[nginx.service]"
    ],
    "smart": {},
    "firewall": {
      "ipset": "entries|on"
    },
    "cpuavg": {
      "period": 5
    },
    "packages": [
      "[nginx]",
      "[alligator]"
    ],
    "cadvisor": {},
    "pidfile": [
      "/path/to/pidfile1",
      "...",
      "[/path/to/pidfileN]"
    ],
    "userprocess": [
      "user1",
      "...",
      "[userN]"
    ],
    "groupprocess": [
      "user1",
      "...",
      "[groupN]"
    ],
    "cgroup": [
      "/cgroup1/",
      "...",
      "/[cgroupN]/"
    ],
    "sysfs": "/path/to/dir",
    "procfs": "/path/to/dir",
    "rundir": "/path/to/dir",
    "usrdir": "/path/to/dir",
    "etcdir": "/path/to/dir",
    "ttl": "10m",
    "log_level": "off"
  },
  "aggregate": [
    {
      "env": {
        "Connection": "close"
      },
      "add_label": {
        "name": "localcluster"
      },
      "pquery": [
        "<query>"
      ],
      "handler": "<parser>",
      "url": "<url>",
      "state": "save",
      "notify": "true",
      "file_stat": "true",
      "checksum": "murmur3",
      "tls_ca": "/path/to/ca/cert",
      "tls_certificate": "/path/to/client/crt",
      "tls_key": "/path/to/client/key",
      "tls_server_name": "server_name",
      "cluster": "repl",
      "instance": "srv1.example.com:1111",
      "key": "<smth>",
      "name": "<smth>",
      "log_level": "level",
      "timeout": "10s",
      "lang": "something",
      "resolve": "<domainname>",
      "follow_redirects": 0
    }
  ],
  "query": [
    {
      "expr": "<expr>",
      "field": [
        "smth"
      ],
      "make": "make",
      "datasource": "<internal>"
    }
  ],
  "action": [
    {
      "name": "<name>",
      "expr": "<expr>",
      "ns": "<namespace>",
      "work_dir": "<directory>",
      "serializer": "<serializer>",
      "follow_redirects": "0",
      "engine": "<engine>",
      "index_template": "<index_template>"
    }
  ],
  "scheduler": [
    {
      "name": "<name>",
      "period": "<1h15s>",
      "datasource": "<internal>",
      "action": "<run-script>",
      "lang": "<call-func>",
      "expr": "<promql>"
    }
  ],
  "x509": [
    {
      "name": "name",
      "path": "/path/to/certs",
      "match": "match",
      "password": "/password/",
      "type": "/type/"
    }
  ],
  "puppeteer": {
    "https://google.com": {
      "headers": {
        "Connection": "close",
        "Host": "hostname"
      },
      "post_data": "body request",
      "timeout": 30000,
      "screenshot": {
        "minimum_code": 400,
        "type": "png",
        "dir": "/path/to/save/pictures/"
      }
    }
  },
  "probe": [
    {
      "name": "http_2xx",
      "prober": "http",
      "follow_redirects": 5,
      "valid_status_codes": ["2xx"]
    },
    {
      "name": "dns_a",
      "prober": "dns",
      "url": "udp://8.8.8.8:53",
      "type": "a"
    },
    {
      "name": "icmp",
      "prober": "icmp",
      "timeout": "5s",
      "loop": 10,
      "percent": 0.5
    },
    {
      "name": "grpc_health",
      "prober": "grpc",
      "service": "foo.Bar",
      "tls": "on",
      "timeout": "5s"
    }
  ]
}
```
