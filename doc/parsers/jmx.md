**Language / Язык:** [English](jmx.md) | [Русский](../ru/parsers/jmx.md)

# JMX

The `jmx` parser is a native JRMP/RMI client for the JMX remote API in JSR 3 (JMX 1.4), chapter 14. It looks up the `RMIServer` stub in an RMI registry, calls `newClient`, then reads MBean attributes. No JVM is started inside Alligator.

JSR 3 defines the connector API and the service URL. The bytes on the wire are Java RMI (JRMP) plus Java serialization, which the specification does not spell out.

## Configuration

```
aggregate {
    jmx jmx://127.0.0.1:19191/jmxrmi;
    jmx service:jmx:rmi:///jndi/rmi://127.0.0.1:12345/jmxrmi?object=java.lang:*;
    jmx tls://127.0.0.1:19191/jmxrmi tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=jvm.example;
}
```

| URL | Meaning |
|-----|---------|
| `jmx://host:port[/name]` | Cleartext RMI registry on `host:port`. Default registry name is `jmxrmi`. |
| `tcp://host:port[/name]` | Same cleartext registry hop as `jmx://`. |
| `tls://host:port[/name]` | TLS to the RMI registry. |
| `service:jmx:rmi:///jndi/rmi://host:port/name` | Standard JMX service URL. The registry address is taken from the `/jndi/rmi://` part. The registry hop is cleartext. |
| `?object=glob` | Legacy ObjectName glob. `*` and `?` are supported. This glob is applied first. Default is every name, up to 100000 MBeans after the other ObjectName filters. |

The scrape uses the standard Alligator TCP/TLS client. Do not put a username or password in the URL.

### Credentials

| Key | Meaning |
|-----|---------|
| `username` | JMX user. Sent with `password` as the two-element `String[]` argument of `RMIServer.newClient`. |
| `password` | JMX password. May be set without `username`. |

When neither key is set, Alligator sends `newClient(null)` and the target stays anonymous. A failed login is not retried anonymously. The scrape fails with `jmx authentication failed`. Passwords are not written to the log. In a plain config, quote a password that contains `:`.

HotSpot `JMXPluggableAuthenticator` and other authenticators that accept the usual two-element string array are supported. Authenticators that expect an arbitrary Java object are not supported.

### TLS

Registry TLS and connector TLS are independent. The TLS files are shared by both hops.

| Key | Meaning |
|-----|---------|
| `tls_ca` | CA file used to verify the server certificate. |
| `tls_certificate` | Client certificate for mTLS. |
| `tls_key` | Client private key. The key must match `tls_certificate`. |
| `tls_server_name` | Name used for SNI and hostname verification. It does not have to match the host inside the RMI stub. |
| `tls_verify` | `on` or `off`. A JMX TLS hop verifies the certificate unless this key is set explicitly. |
| `jmx_registry_tls` | `on` or `off`. Default follows the URL: `tls://` enables registry TLS, other URLs leave it off. `off` together with `tls://` fails the scrape. |
| `jmx_connector_tls` | `auto`, `on`, or `off`. `auto` follows the stub. An SSL stub uses TLS. `on` forces connector TLS. `off` refuses an SSL stub. |

TLS 1.2 and TLS 1.3 are used when the local OpenSSL library provides them. Certificate verification is never turned off automatically. A TLS hop does not fall back to cleartext.

A cleartext registry lookup can still return `javax.rmi.ssl.SslRMIClientSocketFactory`. That connector hop then uses TLS even when the URL was `jmx://`. Any other socket factory fails the scrape. Alligator does not instantiate serialized Java classes.

### ObjectName and attribute filters

| Key | Meaning |
|-----|---------|
| `jmx_include_object_name` | Keep an ObjectName that matches at least one pattern. Repeat the key for more than one pattern. |
| `jmx_exclude_object_name` | Drop an ObjectName that matches any pattern. Excludes win over includes. |
| `jmx_include_attribute` | Request only attributes that match at least one glob. |
| `jmx_exclude_attribute` | Do not request attributes that match any glob. Excludes win over includes. |
| `jmx_include_object_attributes` | JSON object whose keys are ObjectName patterns and whose values are arrays of attribute globs. |
| `jmx_exclude_object_attributes` | Same shape. A matching pair is not requested. |

A pattern that contains `:` is an ObjectName pattern: the domain and each `key=value` are matched separately, and `*` / `?` are globs. A pattern without `:` is a glob over the whole ObjectName. `java.lang:type=Memory,*` matches that name with extra properties. An exact pattern without `*` must list every property.

Precedence is: legacy `?object=` glob, then object excludes, then object includes, then attribute excludes, then attribute includes. With no filters, every readable attribute of every returned name is collected, subject to the limits below.

Excluded attributes are not requested. In a plain config, quote an ObjectName pattern, because the value contains `:`.

```
jmx jmx://127.0.0.1:19191/jmxrmi jmx_include_object_name='java.lang:type=Memory' jmx_exclude_attribute=Verbose;
```

### Mapping rules

`jmx_rules` is a JSON object or an array of objects. In a plain config the JSON must be single-quoted, because the tokenizer otherwise splits on `"` and `{`. The same quoting is required for `jmx_include_object_attributes` and `jmx_exclude_object_attributes`.

Each rule may set:

| Field | Meaning |
|-------|---------|
| `pattern` | PCRE regular expression, at most 512 bytes. Required when `name` is set. |
| `name` | Metric name. `$0` … `$9` are replaced with capture groups. The result is sanitized to a Prometheus name. |
| `help` | Metric help. Requires `name`. |
| `type` | `counter` or `gauge`. Any other value is untyped. |
| `value` | Replacement value. `$0` … `$9` are expanded, then parsed as a number. |
| `valueFactor` | Multiply the sample by this number. |
| `labels` | Object of label names to values. Values may use `$0` … `$9`. |

The first matching rule wins. When any rule is configured, a sample that matches no rule is dropped. When no rule is configured, the sample is emitted as `jmx_value`, unless `jmx_exporter_names` is on.

The match input is:

```
domain<properties>attribute: value
domain<properties><item>attribute: value
```

For `java.lang:type=Memory` and `HeapMemoryUsage.used`, the input is `java.lang<type=Memory><used>HeapMemoryUsage: 1234`. A pattern written for `HeapMemoryUsage: ` does not match that input, because the item sits between the properties and the attribute. Match the item explicitly, for example `java.lang<type=Memory><used>HeapMemoryUsage: (.*)`.

Pattern matching stops after a fixed PCRE match limit. The match input is capped at 2048 bytes.

This is a documented subset of Prometheus JMX Exporter 1.7.0 rules. YAML rule files are not loaded. A rule `name` still replaces the metric name.

### Exporter metric names

| Key | Meaning |
|-----|---------|
| `jmx_exporter_names` | `on` or `off`. Default `off`. `on` emits the Prometheus JMX Exporter default metric name instead of `jmx_value`. |
| `jmx_lowercase_output_name` | `on` or `off`. Default `off`. Used only with `jmx_exporter_names=on`. `on` lowercases the metric name, the same way the exporter YAML key `lowercaseOutputName` does. Label names are not lowercased. |

The default name is built from the ObjectName and the attribute path, then sanitized the same way as the exporter `toSafeName`:

1. The MBean domain.
2. The value of the first ObjectName property, in the order returned by the target. That order is the serialized key-property order, not the canonical sorted order.
3. The attribute name.
4. Each CompositeData or nested item, split on `.`.

Illegal characters become `_`, consecutive underscores collapse, and a name that starts with a digit gets a leading `_`. The first property is part of the metric name. The remaining properties become labels. Label names are sanitized. Label values are the unquoted ObjectName values. Alligator still replaces `"`, `'`, and `\` in every label value, so `CodeHeap 'non-nmethods'` is exported as `CodeHeap _non-nmethods_`.

`java.lang:type=Memory` `HeapMemoryUsage.used` becomes `java_lang_memory_heapmemoryusage_used`. `java.lang:name=CodeCacheManager,type=MemoryManager` `Valid` becomes `java_lang_codecachemanager_valid{type="MemoryManager"}`. Kafka `kafka.cluster:type=Partition,name=AtMinIsr,topic=my-topic,partition=0` `Value` becomes `kafka_cluster_partition_value{name="AtMinIsr",topic="my-topic",partition="0"}`.

In this mode Alligator does not add the `object`, `attribute`, `item`, or `domain` labels. An enum still adds `jmx_enum`. A `TabularData` row index becomes a label, and a column named `value` is omitted from the metric name, matching the exporter. A mapping rule that sets `name` still wins. The labels stay in the exporter shape.

Existing targets keep `jmx_value` until `jmx_exporter_names=on` is set. A scrape still stops at 100000 MBeans or 100000 samples, so a larger JVM can still export fewer series than JMX Exporter.

```
aggregate {
    jmx service:jmx:rmi:///jndi/rmi://127.0.0.1:12345/jmxrmi jmx_exporter_names=on jmx_lowercase_output_name=on;
}
```

## Examples

Plain JMX:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi?object=java.lang:type=Memory;
}
```

Password authentication:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi username=monitorRole password=secret;
}
```

Connector TLS, registry left in cleartext:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=jvm.example;
}
```

Connector TLS and password authentication:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi username=monitorRole password=secret tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=jvm.example;
}
```

Mutual TLS:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi tls_ca=/etc/alligator/jmx-ca.pem tls_certificate=/etc/alligator/jmx-client.pem tls_key=/etc/alligator/jmx-client.key tls_server_name=jvm.example;
}
```

Registry TLS and connector TLS:

```
aggregate {
    jmx tls://127.0.0.1:12345/jmxrmi jmx_registry_tls=on tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=jvm.example;
}
```

ObjectName and attribute filters:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi jmx_include_object_name='java.lang:type=Memory' jmx_exclude_attribute=Verbose;
}
```

CompositeData and TabularData need no extra keys. `HeapMemoryUsage` is a composite. A table row is identified by its index values.

Mapping rules:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi?object=java.lang:type=Memory jmx_rules='[{"pattern":"java.lang<type=Memory><used>HeapMemoryUsage: (.*)","name":"jvm_memory_heap_used","type":"gauge","help":"Heap used","valueFactor":1}]';
}
```

The target JVM for cleartext anonymous collection:

```
-Dcom.sun.management.jmxremote
-Dcom.sun.management.jmxremote.port=12345
-Dcom.sun.management.jmxremote.authenticate=false
-Dcom.sun.management.jmxremote.ssl=false
-Djava.rmi.server.hostname=127.0.0.1
```

`com.sun.management.jmxremote.port` starts both the registry and the connector on that port. HotSpot enables connector SSL by default. Set `com.sun.management.jmxremote.ssl=false` for a cleartext connector, or supply the client TLS files and let the SSL stub select TLS.

For password authentication, set `com.sun.management.jmxremote.authenticate=true` and point `com.sun.management.jmxremote.password.file` and `com.sun.management.jmxremote.access.file` at the HotSpot files.

For registry TLS, also set `com.sun.management.jmxremote.registry.ssl=true` and use `tls://`.

## Metrics

| Metric | Labels | Meaning |
|--------|--------|---------|
| `jmx_up` | | 1 when the last scrape completed, otherwise 0 |
| `jmx_mbeans` | | MBeans whose attributes were read |
| `jmx_samples` | | Numeric samples emitted |
| `jmx_value` | `object`, `attribute`, optional `item`, `domain`, ObjectName keys, and `jmx_enum` | One numeric value. Mapping rules can replace this name. `jmx_exporter_names=on` replaces it with the JMX Exporter default name. |

Boolean attributes are `0` or `1`. Numeric primitive wrappers use their numeric value.

`CompositeData` fields become separate series. Nested fields join the path with `.`, so `inner.n` is one `item`. The flatten depth is limited to 8.

`TabularData` rows use the row key as the first `item` component. A list key is joined with `,`. The row value is then flattened, so a composite field `used` in row `a` becomes `a.used`. An empty table emits nothing. A null cell is skipped. With `jmx_exporter_names=on`, the row index is a label and is not part of the metric name.

`java.util.Date`, `java.sql.Date`, `java.sql.Time`, and `java.sql.Timestamp` are emitted as Unix epoch milliseconds. The JMX Exporter default output uses seconds.

An enum is emitted as `1`, with the constant name in the `jmx_enum` label. Alligator does not invent an ordinal.

String attributes and other unsupported values are skipped and logged at debug level. They do not fail the scrape.

ObjectName keys such as `type=Memory` become labels (`type="Memory"`). With `jmx_exporter_names=on`, the first property value is part of the metric name and only the remaining properties are labels.

## Collection behavior

The client calls `queryNames`, then `getMBeanInfo`, then bulk `getAttributes`. If the bulk reply fails or omits a requested attribute, that attribute is retried once with `getAttribute`. A missing or unsupported attribute does not fail the scrape. A transport error does.

Only attributes that were requested are emitted. A bulk reply cannot add an attribute that the filter excluded.

## Limits

- IIOP, JMXMP, and `/stub/` service URLs are not supported. Use the registry form.
- Only `SslRMIClientSocketFactory` is accepted.
- Java 8 may return the stub as a dynamic proxy. The proxy is accepted only for `RMIServer` or `RMIConnection` with a `RemoteObjectInvocationHandler`. Other proxy interfaces are rejected.
- A scrape reads at most 100000 MBeans, 64 readable attributes per MBean, and 100000 samples. ObjectName filters run before the MBean cap. One `queryNames` reply may contain at most 100000 names. A scrape that hits the MBean, attribute, or sample limit logs a warning. A reply past the name, packet, or handle limit fails the scrape.
- Each wait uses the aggregate `timeout` (default 5000 ms). The timer restarts after every JRMP reply.
- Serialized data is length-checked. Malformed stubs and truncated replies fail the scrape.
- Deep or cyclic values stop at the flatten depth and are skipped.

## Security

Treat the remote JVM as untrusted input. Stub parsing accepts only the standard SSL socket factory and does not run Java code. TLS verification stays on unless `tls_verify=off` is set explicitly. Keep `password`, `tls_key`, and the password file out of world-readable configs. The aggregate URL must not contain the JMX password.

[Prometheus jmx_exporter](https://github.com/prometheus/jmx_exporter) remains useful when the exposition names must match that project exactly. This parser emits live MBean attributes, with the rule subset above when `jmx_rules` is set.
