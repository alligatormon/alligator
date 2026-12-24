**Language / Язык:** [English](../../mtail/configuration.md) | [Русский](configuration.md)

# Конфигурация Mtail

На этой странице описано, как настроить модуль `mtail` в Alligator.

## Обзор

Обычно mtail настраивается в двух местах:

1. Блок `mtail { ... }`: регистрирует и компилирует скрипты mtail
2. Блок `entrypoint { ... }`: принимает входные данные и назначает `handler mtail`

Оба варианта доступны через статическую конфигурацию или динамические payload API.

## Контекст `mtail`

Контекст `mtail` определяет именованную программу-скрипт.

### Обязательные поля

- `name` — уникальный ключ контекста
- `script` — путь к файлу скрипта mtail

### Необязательные поля

- `key` — необязательный пользовательский ключ (сохраняется с контекстом)
- `log_level_parser`
- `log_level_lexer`
- `log_level_generator`
- `log_level_compiler`
- `log_level_vm`
- `log_level_pcre`

Все поля `log_level_*` принимают обычные имена уровней логирования Alligator.

### Пример

```
mtail {
    name nginx_mtail;
    script /etc/alligator/mtail/nginx.mtail;
    log_level_vm debug;
}
```

## Интеграция с Entrypoint

Для обработки входящих payload с помощью mtail:

- установите `handler mtail`
- установите `mtail <name>`, чтобы привязать этот entrypoint к именованной программе mtail

### Минимальный пример

```
entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail nginx_mtail;
}
```

### Полезные необязательные поля Entrypoint

Часто полезны в пайплайнах mtail:

- `log_level` — детализация парсера/логов для runtime entrypoint
- `namespace` — префикс пространства имён метрик
- `env` — передача значений окружения, используемых при генерации запросов
- `allow` / `deny` — сетевые ACL
- `tls_certificate` / `tls_key` / `tls_ca` — настройки TLS-слушателя
- `mtail_full_export_interval` — как часто выполнять полный экспорт переменных mtail для **обновления TTL метрик** (см. ниже)

## `mtail_full_export_interval`

После каждого фрагмента ingest Alligator экспортирует переменные VM mtail в метрики. Для производительности обычно экспортируются только переменные, **затронутые** в этом фрагменте. Неактивным сериям с метками всё же нужен периодический **полный** экспорт, чтобы `metric_add` выполнялся для каждой переменной и обновлял TTL в expire-tree (та же идея, что и глобальный `ttl`).

Этот параметр задаёт **минимальный интервал в секундах по wall-clock** между такими полными экспортами.

### Жизненный цикл переменных VM и TTL экспортируемых метрик

Это два независимых механизма:

| Механизм | Чем управляется | Часы | Эффект |
|----------|----------------|------|--------|
| Жизненный цикл записей VM (`del ... after`) | Скрипт mtail | Монотонное время обработки | Удаляет запись карты в памяти и её экспортируемую серию после последней записи + длительности |
| LRU-вытеснение по `limit N` | Объявление в скрипте mtail | Порядок обращений | Сначала освобождает истёкшие записи, затем синхронно вытесняет наименее недавно использованную живую запись при превышении лимита |
| TTL экспортируемых метрик / полный экспорт | `mtail_full_export_interval` и TTL метрик Alligator (`ttl`) | Wall-clock | Обновляет или истекает серии метрик Alligator на неактивных потоках |

`mtail_full_export_interval` управляет только частотой обновления **TTL метрик** через экспорт всех оставшихся переменных. Он не продлевает жизнь удалённых, истёкших или вытесненных значений VM, а полный экспорт обходит только записи, всё ещё присутствующие в хранилище VM. GC истёкших значений запускается под блокировкой контекста при ingest и из периодического housekeeping; при чтении и вставке на пределе `limit` истечение проверяется сразу, независимо от расписания GC.

Длительности в `del ... after` в скриптах задаются литералами в стиле Go: `ns`, `us`, `µs`, `μs`, `ms`, `s`, `m`, `h`, составные значения вроде `1h30m`, дробные вроде `1.5h` (внутри хранятся в наносекундах).

Явное удаление, истечение TTL и LRU-вытеснение одинаково немедленно удаляют соответствующую видимую серию Alligator (counter, gauge, компоненты гистограммы bucket/sum/count с учётом меток, transforms и namespace). У `hidden`-карт нет экспортируемых серий по ключам, поэтому меняются только внутреннее состояние и метрики жизненного цикла.

Перезагрузка программы (создание/замена контекста mtail с тем же `name`) начинает новое поколение VM: старые хранилища переменных и экспортируемые серии удаляются, `amtail_variables_prepared` сбрасывается, состояние корреляции не сохраняется. Та же очистка выполняется при удалении контекста.

Доступны низкокардинальные метрики жизненного цикла с метками `program`, `context`, `variable` (имя объявления, никогда не значения ключей вроде `queue_id`):

- `alligator_mtail_variables_entries` (gauge)
- `alligator_mtail_variables_deleted_total` (counter)
- `alligator_mtail_variables_expired_total` (counter)
- `alligator_mtail_variables_evicted_total` (counter)

Эти серии исчезают при сбросе поколения контекста или удалении контекста.

### Поведение

- **По умолчанию:** если параметр опущен или задано недопустимое значение, интервал составляет **10 секунд** (то же, что и при отсутствии поля в JSON / plain config).
- **Допустимый диапазон:** `1` … `86400000` секунд (значения вне диапазона игнорируются; применяется значение по умолчанию).
- **Допустимые формы** (как у `ttl` entrypoint):
  - JSON **integer** или **real** (секунды).
  - JSON **string** с единицами длительности, например `"120s"`, `"2m"`, `"1h"` (разбирается через `get_sec_from_human_range`).

### Где задавать

| Источник | Как |
|--------|-----|
| Plain **entrypoint** | `mtail_full_export_interval 120;` (числовой токен, секунды) |
| Plain **aggregate** | `mtail_full_export_interval=120` внутри строки aggregate (тот же стиль `key=value`, что и `ttl=`) |
| API **entrypoint** JSON | `"mtail_full_export_interval": 120` или `"mtail_full_export_interval": "2m"` |
| API **aggregate** JSON | тот же ключ в объекте aggregate, передаваемом в `context_arg_json_fill` |

Значение сохраняется в **`context_arg`** парсера для этого entrypoint или aggregate, поэтому каждый поток может использовать свой интервал.

### Пример plain entrypoint

```
entrypoint {
    udp 0.0.0.0:5140;
    handler mtail;
    mtail myscript;
    mtail_full_export_interval 120;
}
```

### Пример API entrypoint

```
{
  "entrypoint": [
    {
      "udp": ["0.0.0.0:5140"],
      "handler": "mtail",
      "mtail": "myscript",
      "mtail_full_export_interval": "2m"
    }
  ]
}
```

### Пример aggregate (plain)

```
aggregate {
    mtail udp://127.0.0.1:5140 mtail_full_export_interval=90 name=myscript;
}
```

## Конфигурация через API

Контексты Mtail поддерживаются payload v1 API в секции `mtail`.

### Создание или обновление

```
{
  "mtail": [
    {
      "name": "nginx_mtail",
      "script": "/etc/alligator/mtail/nginx.mtail",
      "log_level_vm": "debug"
    }
  ]
}
```

### Удаление

Удаление использует ту же структуру, идентификация по `name`.

```
{
  "mtail": [
    {
      "name": "nginx_mtail"
    }
  ]
}
```

При HTTP `DELETE` Alligator вызывает внутренний путь удаления контекста mtail.

## Замечания и поведение

- Если контекст с тем же `name` уже существует, он заменяется. Замена начинает новое поколение состояния VM: старые хранилища переменных и их экспортируемые серии удаляются, состояние корреляции не сохраняется.
- Если файл скрипта нельзя прочитать, создание контекста завершается ошибкой.
- Если для обработчика mtail нет пригодного скомпилированного контекста, статус парсера для этого payload помечается как failed.
- Значение `mtail` на уровне entrypoint сохраняется в имени контекста парсера и используется для поиска.
- Истечение записей VM (`del ... after`) использует монотонное время обработки, а не wall-clock, и не связано с TTL экспортируемых метрик. Удаление или истечение видимой записи сразу удаляет её серию Alligator, и последующий полный экспорт её не возвращает.
- Карты `hidden ... limit N` остаются ограниченными без создания серий по ключам. Счётчики жизненного цикла (`alligator_mtail_variables_*`) имеют только метки `program`, `context`, `variable` и удаляются вместе с контекстом.

## Рекомендуемая структура

Для удобства сопровождения:

- храните скрипты в отдельном каталоге (например, `/etc/alligator/mtail/`)
- используйте стабильные имена контекстов (`service_parser`, `pipeline_parser` и т. п.)
- держите один логический скрипт на один контекст mtail

## Примеры конфигурации

### Пример 1: Aggregate с файловым источником и контекстом скрипта mtail

```
aggregate {
    mtail file:///var/log/maillog name=postfix log_level=info notify=only state=stream;
    mtail kafka://127.0.0.1:9092/maillog?group.id=alligator-mtail name=postfix;
}

mtail {
    name postfix;
    script /etc/alligator/mtail/postfix.mtail;
}
```

Используйте, когда Alligator читает логи из файла (или топика Kafka — [kafka_logs.md](../parsers/kafka_logs.md)) и разбирает их программой mtail, выбранной через `name=postfix`.

Ядро: `mtail kmsg:// name=kernel;` — [kmsg.md](../../kmsg.md).

### Пример 2: Несколько скриптов и выделенные порты

```
mtail {
    name nginx_access;
    script /etc/alligator/mtail/nginx_access.mtail;
}

mtail {
    name app_errors;
    script /etc/alligator/mtail/app_errors.mtail;
    log_level_vm debug;
}

entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail nginx_access;
    namespace web;
}

entrypoint {
    bind 0.0.0.0:19102;
    handler mtail;
    mtail app_errors;
    namespace app;
}
```

Используйте этот шаблон, когда у каждого потока логов своя грамматика и разбор должен выполнять отдельная программа mtail.

### Пример 3: Защищённая точка приёма mtail

```
mtail {
    name secure_logs;
    script /etc/alligator/mtail/secure_logs.mtail;
}

entrypoint {
    bind 0.0.0.0:19443;
    handler mtail;
    mtail secure_logs;
    tls_certificate /etc/alligator/tls/server.crt;
    tls_key /etc/alligator/tls/server.key;
    tls_ca /etc/alligator/tls/ca.crt;
    allow 10.10.0.0/16;
    deny 0.0.0.0/0;
}
```

Используйте для production-приёма, где только доверенные клиенты могут отправлять логи.

### Пример 4: Динамическая регистрация через API и обновление entrypoint

Создание/обновление контекстов mtail:

```
POST /api/v1/config
Content-Type: application/json

{
  "mtail": [
    {
      "name": "nginx_access",
      "script": "/etc/alligator/mtail/nginx_access.mtail"
    },
    {
      "name": "app_errors",
      "script": "/etc/alligator/mtail/app_errors.mtail",
      "log_level_vm": "debug"
    }
  ]
}
```

Настройка entrypoint, ссылающихся на них:

```
POST /api/v1/config
Content-Type: application/json

{
  "entrypoint": [
    {
      "bind": "0.0.0.0:19101",
      "handler": "mtail",
      "mtail": "nginx_access",
      "namespace": "web"
    },
    {
      "bind": "0.0.0.0:19102",
      "handler": "mtail",
      "mtail": "app_errors",
      "namespace": "app"
    }
  ]
}
```
