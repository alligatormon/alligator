**Language / Язык:** [English](../../parsers/jmx.md) | [Русский](jmx.md)

# JMX

Парсер `jmx` — нативный клиент JRMP/RMI для удалённого API JMX из JSR 3 (JMX 1.4), глава 14. Он находит stub `RMIServer` в RMI registry, вызывает `newClient` и читает атрибуты MBean. JVM внутри Alligator не запускается.

JSR 3 задаёт API коннектора и service URL. Байты на проводе — Java RMI (JRMP) и Java serialization; спецификация их не расписывает.

## Настройка

```
aggregate {
    jmx jmx://127.0.0.1:19191/jmxrmi;
    jmx service:jmx:rmi:///jndi/rmi://127.0.0.1:12345/jmxrmi?object=java.lang:*;
    jmx tls://127.0.0.1:19191/jmxrmi tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=jvm.example;
}
```

| URL | Смысл |
|-----|--------|
| `jmx://host:port[/name]` | Открытый RMI registry на `host:port`. Имя по умолчанию — `jmxrmi`. |
| `tcp://host:port[/name]` | Тот же открытый registry, что и у `jmx://`. |
| `tls://host:port[/name]` | TLS до RMI registry. |
| `service:jmx:rmi:///jndi/rmi://host:port/name` | Стандартный JMX service URL. Адрес registry берётся из части `/jndi/rmi://`. Hop до registry открытый. |
| `?object=glob` | Старый glob по ObjectName. Поддерживаются `*` и `?`. Этот glob применяется первым. По умолчанию — все имена, не больше 100000 MBean после остальных фильтров ObjectName. |

Scrape идёт через стандартный TCP/TLS-клиент Alligator. Имя пользователя и пароль в URL не задаются.

### Учётные данные

| Ключ | Смысл |
|------|--------|
| `username` | Пользователь JMX. Вместе с `password` уходит как `String[]` из двух элементов в `RMIServer.newClient`. |
| `password` | Пароль JMX. Можно задать без `username`. |

Если оба ключа не заданы, Alligator отправляет `newClient(null)`, и цель остаётся анонимной. После ошибки входа анонимный повтор не делается. Scrape завершается с `jmx authentication failed`. Пароль в лог не пишется. В plain-конфиге пароль с `:` нужно взять в кавычки.

Поддерживаются HotSpot `JMXPluggableAuthenticator` и другие authenticators, которые принимают обычный массив из двух строк. Authenticator, который ждёт произвольный Java-объект, не поддерживается.

### TLS

TLS registry и TLS коннектора задаются отдельно. Файлы TLS общие для обоих hop.

| Ключ | Смысл |
|------|--------|
| `tls_ca` | Файл CA для проверки сертификата сервера. |
| `tls_certificate` | Клиентский сертификат для mTLS. |
| `tls_key` | Клиентский закрытый ключ. Ключ должен соответствовать `tls_certificate`. |
| `tls_server_name` | Имя для SNI и проверки hostname. Оно может не совпадать с host внутри RMI stub. |
| `tls_verify` | `on` или `off`. TLS hop JMX проверяет сертификат, пока этот ключ не задан явно. |
| `jmx_registry_tls` | `on` или `off`. По умолчанию зависит от URL: `tls://` включает TLS registry, остальные URL оставляют его выключенным. `off` вместе с `tls://` завершает scrape ошибкой. |
| `jmx_connector_tls` | `auto`, `on` или `off`. `auto` следует за stub. SSL stub включает TLS. `on` принудительно включает TLS коннектора. `off` отвергает SSL stub. |

Используются TLS 1.2 и TLS 1.3, если их даёт локальная библиотека OpenSSL. Проверка сертификата сама не выключается. TLS hop не переходит на открытый текст.

Открытый lookup в registry может вернуть `javax.rmi.ssl.SslRMIClientSocketFactory`. Тогда hop коннектора идёт по TLS, даже если URL был `jmx://`. Любая другая socket factory завершает scrape ошибкой. Alligator не создаёт экземпляры сериализованных Java-классов.

### Фильтры ObjectName и атрибутов

| Ключ | Смысл |
|------|--------|
| `jmx_include_object_name` | Оставить ObjectName, который подходит хотя бы под один шаблон. Ключ можно повторить. |
| `jmx_exclude_object_name` | Отбросить ObjectName, который подходит под любой шаблон. Exclude сильнее include. |
| `jmx_include_attribute` | Запрашивать только атрибуты, которые подходят хотя бы под один glob. |
| `jmx_exclude_attribute` | Не запрашивать атрибуты, которые подходят под любой glob. Exclude сильнее include. |
| `jmx_include_object_attributes` | JSON-объект: ключ — шаблон ObjectName, значение — массив glob атрибутов. |
| `jmx_exclude_object_attributes` | Та же форма. Подходящая пара не запрашивается. |

Шаблон с `:` — это шаблон ObjectName: domain и каждая пара `key=value` сравниваются отдельно, `*` и `?` работают как glob. Шаблон без `:` — glob по всему ObjectName. `java.lang:type=Memory,*` подходит к этому имени с дополнительными свойствами. Точный шаблон без `*` должен перечислить все свойства.

Порядок такой: старый glob `?object=`, затем exclude объектов, затем include объектов, затем exclude атрибутов, затем include атрибутов. Без фильтров собирается каждый читаемый атрибут каждого возвращённого имени, в пределах ограничений ниже.

Исключённые атрибуты не запрашиваются. В plain-конфиге шаблон ObjectName нужно взять в кавычки, потому что в значении есть `:`.

```
jmx jmx://127.0.0.1:19191/jmxrmi jmx_include_object_name='java.lang:type=Memory' jmx_exclude_attribute=Verbose;
```

### Правила отображения

`jmx_rules` — JSON-объект или массив объектов. В plain-конфиге JSON нужно взять в одинарные кавычки, иначе tokenizer разрежет значение по `"` и `{`. Так же нужно кавычить `jmx_include_object_attributes` и `jmx_exclude_object_attributes`.

У правила могут быть поля:

| Поле | Смысл |
|------|--------|
| `pattern` | Регулярное выражение, не длиннее 512 байт. Обязательно, если задан `name`. |
| `name` | Имя метрики. `$0` … `$9` заменяются группами захвата. Результат приводится к имени Prometheus. |
| `help` | Справка метрики. Требует `name`. |
| `type` | `counter` или `gauge`. Любое другое значение даёт untyped. |
| `value` | Подставляемое значение. `$0` … `$9` раскрываются, затем строка читается как число. |
| `valueFactor` | Умножить значение на это число. |
| `labels` | Объект имён лейблов и значений. В значении можно использовать `$0` … `$9`. |

Побеждает первое подошедшее правило. Если задано хотя бы одно правило, значение без совпадения отбрасывается. Если правил нет, значение пишется как `jmx_value`, пока не включён `jmx_exporter_names`.

Строка для сопоставления:

```
domain<properties>attribute: value
domain<properties><item>attribute: value
```

Для `java.lang:type=Memory` и `HeapMemoryUsage.used` строка такая: `java.lang<type=Memory><used>HeapMemoryUsage: 1234`. Шаблон вида `HeapMemoryUsage: ` эту строку не покрывает, потому что item стоит между свойствами и атрибутом. Item нужно указать явно, например `java.lang<type=Memory><used>HeapMemoryUsage: (.*)`.

Сопоставление останавливается после фиксированного лимита совпадений. Строка обрезается до 2048 байт.

Это описанное подмножество правил Prometheus JMX Exporter 1.7.0. YAML-файлы правил не загружаются. Поле `name` у правила по-прежнему заменяет имя метрики.

### Имена метрик как у exporter

| Ключ | Смысл |
|-----|---------|
| `jmx_exporter_names` | `on` или `off`. По умолчанию `off`. При `on` вместо `jmx_value` пишется имя по умолчанию Prometheus JMX Exporter. |
| `jmx_lowercase_output_name` | `on` или `off`. По умолчанию `off`. Действует только вместе с `jmx_exporter_names=on`. При `on` имя метрики переводится в нижний регистр, как ключ YAML `lowercaseOutputName`. Имена лейблов не меняются. |

Имя по умолчанию собирается из ObjectName и пути атрибута и затем проходит ту же очистку, что exporter `toSafeName`:

1. Домен MBean.
2. Значение первого свойства ObjectName в том порядке, в каком его вернул target. Это порядок ключей при сериализации, а не каноническая сортировка.
3. Имя атрибута.
4. Каждый элемент CompositeData или вложенный item, разделённый `.`.

Недопустимые символы становятся `_`, подряд идущие подчёркивания схлопываются, а имя с цифры в начале получает ведущий `_`. Первое свойство входит в имя метрики. Остальные свойства становятся лейблами. Имена лейблов очищаются. Значения лейблов — значения ObjectName без кавычек. Alligator по-прежнему заменяет `"`, `'` и `\` в каждом значении лейбла, поэтому `CodeHeap 'non-nmethods'` пишется как `CodeHeap _non-nmethods_`.

`java.lang:type=Memory` и `HeapMemoryUsage.used` дают `java_lang_memory_heapmemoryusage_used`. `java.lang:name=CodeCacheManager,type=MemoryManager` и `Valid` дают `java_lang_codecachemanager_valid{type="MemoryManager"}`. Kafka `kafka.cluster:type=Partition,name=AtMinIsr,topic=my-topic,partition=0` и `Value` дают `kafka_cluster_partition_value{name="AtMinIsr",topic="my-topic",partition="0"}`.

В этом режиме Alligator не добавляет лейблы `object`, `attribute`, `item` и `domain`. Enum по-прежнему добавляет `jmx_enum`. Индекс строки `TabularData` становится лейблом, а колонка с именем `value` не входит в имя метрики, как у exporter. Правило с полем `name` по-прежнему побеждает. Лейблы остаются в форме exporter.

Существующие target продолжают писать `jmx_value`, пока не задан `jmx_exporter_names=on`. Scrape по-прежнему останавливается на 100000 MBean или 100000 значениях, поэтому более крупная JVM может отдать меньше рядов, чем JMX Exporter.

```
aggregate {
    jmx service:jmx:rmi:///jndi/rmi://127.0.0.1:12345/jmxrmi jmx_exporter_names=on jmx_lowercase_output_name=on;
}
```

## Примеры

Открытый JMX:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi?object=java.lang:type=Memory;
}
```

Пароль:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi username=monitorRole password=secret;
}
```

TLS коннектора, registry остаётся открытым:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=jvm.example;
}
```

TLS коннектора и пароль:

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

TLS registry и TLS коннектора:

```
aggregate {
    jmx tls://127.0.0.1:12345/jmxrmi jmx_registry_tls=on tls_ca=/etc/alligator/jmx-ca.pem tls_server_name=jvm.example;
}
```

Фильтры ObjectName и атрибутов:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi jmx_include_object_name='java.lang:type=Memory' jmx_exclude_attribute=Verbose;
}
```

Для CompositeData и TabularData отдельные ключи не нужны. `HeapMemoryUsage` — composite. Строка таблицы задаётся значениями индекса.

Правила отображения:

```
aggregate {
    jmx jmx://127.0.0.1:12345/jmxrmi?object=java.lang:type=Memory jmx_rules='[{"pattern":"java.lang<type=Memory><used>HeapMemoryUsage: (.*)","name":"jvm_memory_heap_used","type":"gauge","help":"Heap used","valueFactor":1}]';
}
```

Целевая JVM для открытого анонимного сбора:

```
-Dcom.sun.management.jmxremote
-Dcom.sun.management.jmxremote.port=12345
-Dcom.sun.management.jmxremote.authenticate=false
-Dcom.sun.management.jmxremote.ssl=false
-Djava.rmi.server.hostname=127.0.0.1
```

`com.sun.management.jmxremote.port` поднимает registry и коннектор на одном порту. У HotSpot SSL коннектора включён по умолчанию. Для открытого коннектора задайте `com.sun.management.jmxremote.ssl=false`, либо укажите клиентские TLS-файлы и дайте SSL stub выбрать TLS.

Для пароля задайте `com.sun.management.jmxremote.authenticate=true` и укажите `com.sun.management.jmxremote.password.file` и `com.sun.management.jmxremote.access.file`.

Для TLS registry дополнительно задайте `com.sun.management.jmxremote.registry.ssl=true` и используйте `tls://`.

## Метрики

| Метрика | Лейблы | Смысл |
|---------|--------|--------|
| `jmx_up` | | 1, если последний scrape завершился, иначе 0 |
| `jmx_mbeans` | | Сколько MBean удалось прочитать |
| `jmx_samples` | | Сколько числовых значений записано |
| `jmx_value` | `object`, `attribute`, при необходимости `item`, `domain`, ключи ObjectName и `jmx_enum` | Одно числовое значение. Правила отображения могут заменить это имя. `jmx_exporter_names=on` заменяет его именем по умолчанию JMX Exporter. |

Булевы атрибуты записываются как `0` или `1`. Числовые обёртки примитивов дают своё число.

Поля `CompositeData` становятся отдельными рядами. Вложенные поля соединяются через `.`, поэтому `inner.n` — один `item`. Глубина flatten ограничена 8.

Строки `TabularData` берут ключ строки как первую часть `item`. Ключ-список соединяется через `,`. Затем значение строки flatten, поэтому поле `used` в строке `a` становится `a.used`. Пустая таблица ничего не пишет. Пустая ячейка пропускается. При `jmx_exporter_names=on` индекс строки становится лейблом и не входит в имя метрики.

`java.util.Date`, `java.sql.Date`, `java.sql.Time` и `java.sql.Timestamp` пишутся как миллисекунды Unix epoch. Вывод JMX Exporter по умолчанию использует секунды.

Enum пишется как `1`, имя константы попадает в лейбл `jmx_enum`. Порядковый номер Alligator не выдумывает.

Строковые атрибуты и другие неподдерживаемые значения пропускаются и пишутся в debug-лог. Scrape из-за них не падает.

Ключи ObjectName вида `type=Memory` становятся лейблами (`type="Memory"`). При `jmx_exporter_names=on` значение первого свойства входит в имя метрики, и лейблами становятся только остальные свойства.

## Как идёт сбор

Клиент вызывает `queryNames`, затем `getMBeanInfo`, затем пакетный `getAttributes`. Если пакетный ответ завершился ошибкой или в нём нет запрошенного атрибута, этот атрибут один раз повторяется через `getAttribute`. Отсутствующий или неподдерживаемый атрибут scrape не валит. Ошибка транспорта валит.

Пишутся только запрошенные атрибуты. Пакетный ответ не может добавить атрибут, который фильтр исключил.

## Ограничения

- IIOP, JMXMP и URL вида `/stub/` не поддерживаются. Нужна форма с registry.
- Принимается только `SslRMIClientSocketFactory`.
- Java 8 может вернуть stub как dynamic proxy. Такой proxy принимается только для `RMIServer` или `RMIConnection` с `RemoteObjectInvocationHandler`. Другие интерфейсы proxy отвергаются.
- За один scrape читается не больше 100000 MBean, 64 читаемых атрибутов на MBean и 100000 значений. Фильтры ObjectName применяются до лимита MBean. В одном ответе `queryNames` может быть не больше 100000 имён. Если scrape упирается в лимит MBean, атрибутов или значений, пишется предупреждение. Ответ сверх лимита имён, пакета или handles завершает scrape ошибкой.
- Каждое ожидание использует `timeout` aggregate (по умолчанию 5000 мс). Таймер перезапускается после каждого ответа JRMP.
- Длины в сериализованных данных проверяются. Битый stub и обрезанный ответ завершают scrape ошибкой.
- Слишком глубокие значения останавливаются на пределе flatten и пропускаются.

## Безопасность

Удалённую JVM нужно считать недоверенным вводом. Разбор stub принимает только стандартную SSL socket factory и не исполняет Java-код. Проверка TLS остаётся включённой, пока явно не задан `tls_verify=off`. `password`, `tls_key` и файл паролей не должны быть доступны всем на чтение. Пароль JMX нельзя класть в URL aggregate.

[Prometheus jmx_exporter](https://github.com/prometheus/jmx_exporter) по-прежнему удобен, когда имена exposition должны совпасть с этим проектом полностью. Этот парсер пишет текущие атрибуты MBean, а при `jmx_rules` — описанное выше подмножество правил.
