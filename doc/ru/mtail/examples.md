**Language / Язык:** [English](../../mtail/examples.md) | [Русский](examples.md)

# Примеры Mtail

На этой странице собраны практические примеры использования mtail в Alligator.

## 1) Базовый счётчик строк

Скрипт mtail (`/etc/alligator/mtail/linecount.mtail`):

```
counter lines_total

/$/ {
  lines_total++
}
```

Конфигурация Alligator:

```
mtail {
    name linecount;
    script /etc/alligator/mtail/linecount.mtail;
}

entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail linecount;
}
```

Каждая принятая строка увеличивает `lines_total`.

## 2) Гистограмма по HTTP-коду

Скрипт mtail (`/etc/alligator/mtail/latency.mtail`):

```
histogram webserver_latency_by_code by code buckets 0, 1, 2, 4, 8

/latency=(?P<latency>\d+)s httpcode=(?P<httpcode>\d+)/ {
    webserver_latency_by_code [$httpcode] = $latency
}
```

Ожидаемые семейства метрик:

- `webserver_latency_by_code_bucket{le="..."}`
- `webserver_latency_by_code_sum`
- `webserver_latency_by_code_count`

## 3) Несколько программ Mtail

Можно зарегистрировать несколько контекстов и привязать их к разным entrypoint.

```
mtail {
    name nginx_access;
    script /etc/alligator/mtail/nginx_access.mtail;
}

mtail {
    name app_errors;
    script /etc/alligator/mtail/app_errors.mtail;
}

entrypoint {
    bind 0.0.0.0:19101;
    handler mtail;
    mtail nginx_access;
}

entrypoint {
    bind 0.0.0.0:19102;
    handler mtail;
    mtail app_errors;
}
```

## 4) Динамическая регистрация через API

Зарегистрировать контекст mtail во время работы:

```
POST /api/v1/config
Content-Type: application/json

{
  "mtail": [
    {
      "name": "linecount",
      "script": "/etc/alligator/mtail/linecount.mtail"
    }
  ]
}
```

Удалить контекст:

```
DELETE /api/v1/config
Content-Type: application/json

{
  "mtail": [
    { "name": "linecount" }
  ]
}
```

## 5) Советы по отладке

- Задайте уровни логирования стадий mtail (`log_level_vm`, `log_level_parser` и т. д.) в блоке `mtail {}`.
- Установите `log_level debug` на `entrypoint {}`, чтобы наблюдать поведение во время выполнения.
- Если метрики отсутствуют, проверьте:
  - путь к скрипту существует и доступен для чтения Alligator
  - `entrypoint.handler` равен `mtail`
  - `entrypoint.mtail` ссылается на существующее имя контекста mtail

## 6) Ожидания по формату входных данных

Обработчик mtail обрабатывает текстовые потоки построчно (разделитель `\n`):

- полные строки выполняются немедленно
- незавершённый хвост строки буферизуется
- буферизованный хвост дописывается к следующему входящему фрагменту

Это важно для доставки логов по TCP/HTTP chunked, когда записи могут разбиваться между пакетами.

## 7) `zip()` по массивам `split()` (расширение amtail)

`zip` обходит несколько именованных массивов `split()` синхронно (как Python `zip`, до самой короткой; arity ≤ 8):

```
gauge upstream_rt by server
counter upstream_st by server

/(?P<rt>[^ ]+) (?P<st>[^ ]+) (?P<sv>[^ ]+)/ {
  $responses = split(",", $rt)
  $statuses = split(",", $st)
  $servers = split(",", $sv)
  zip($servers, $responses, $statuses) as ($server, $rtv, $stv) {
    upstream_rt[$server] = $rtv
    upstream_st[$server] = $stv
  }
}
```

Пустой источник → `split` count `0` → тело `zip` не выполняется. Для одного массива: `range($arr) as $x { }`.

JSON access-логи nginx (retries по `","`, fallback / вторая группа по `" : "`): см. примеры amtail

- [`examples/zip_basic.mtail`](https://github.com/alligatormon/amtail/blob/main/examples/zip_basic.mtail)
- [`examples/nginx_json_upstream.mtail`](https://github.com/alligatormon/amtail/blob/main/examples/nginx_json_upstream.mtail)
- обзор: [`examples/README.md`](https://github.com/alligatormon/amtail/blob/main/examples/README.md)

(Также в `src/external/amtail/examples/` этого репозитория.)

## 8) Корреляция Postfix по `queue_id` (hidden-карты, `del`, `del ... after`, `limit`)

Сопоставление записей очереди Postfix с метаданными кампании без экспорта `queue_id` как метки. Обе карты корреляции — `hidden`, поэтому серии метрик на каждый queue не создаются.

Скрипт mtail (`/etc/alligator/mtail/postfix_correlation.mtail`):

```
hidden text campaign_id_by_queue by queue_id limit 100000
hidden text campaign_run_by_queue by queue_id limit 100000

counter campaign_started by campaign_id, campaign_run
counter campaign_delivered by campaign_id, campaign_run

/^queued (?P<queue_id>\w+) (?P<campaign_id>\w+) (?P<campaign_run>\w+)$/ {
  campaign_id_by_queue[$queue_id] = $campaign_id
  campaign_run_by_queue[$queue_id] = $campaign_run
  campaign_started[$campaign_id, $campaign_run]++
  del campaign_id_by_queue[$queue_id] after 48h
  del campaign_run_by_queue[$queue_id] after 48h
}

/^delivered (?P<queue_id>\w+)$/ {
  $cid = campaign_id_by_queue[$queue_id]
  $crun = campaign_run_by_queue[$queue_id]
  if ($cid != "" && $crun != "") {
    campaign_delivered[$cid, $crun]++
  }
  del campaign_id_by_queue[$queue_id]
  del campaign_run_by_queue[$queue_id]
}
```

Поведение жизненного цикла:

- Нормальное завершение: строка `delivered` читает hidden-значения и сразу делает `del` обеих записей.
- Потерянное событие завершения: `del ... after 48h` истекает через 48 часов после последней записи (монотонное время обработки). Планирование истечения не считается записью, а чтения не продлевают TTL.
- Всплеск кардинальности: `limit 100000` синхронно вытесняет LRU-запись, когда новый `queue_id` превысил бы лимит.
- Чтение отсутствующего/истёкшего ключа возвращает пустую строку и ничего не создаёт и не вытесняет.
- `campaign_started` / `campaign_delivered` экспортируют только метки `campaign_id` и `campaign_run`; `queue_id` никогда не становится меткой.
- Метрики жизненного цикла `alligator_mtail_variables_entries`, `alligator_mtail_variables_deleted_total`, `alligator_mtail_variables_expired_total` и `alligator_mtail_variables_evicted_total` имеют метки `program`, `context`, `variable` для наблюдаемости без кардинальности по queue.
- Перезагрузка контекста `mtail` очищает состояние корреляции и экспортируемые серии предыдущего поколения.

См. также встроенный пример: `src/external/amtail/examples/postfix_correlation.mtail`.

## 9) Примеры скриптов upstream Google mtail

Готовые программы mtail см. в официальном каталоге примеров:

- https://github.com/google/mtail/tree/main/examples

Полезные стартовые скрипты:

- postfix: https://github.com/google/mtail/blob/main/examples/postfix.mtail
- linecount: https://github.com/google/mtail/blob/main/examples/linecount.mtail
- histogram: https://github.com/google/mtail/blob/main/examples/histogram.mtail
- mysql slow queries: https://github.com/google/mtail/blob/main/examples/mysql_slowqueries.mtail
- apache combined: https://github.com/google/mtail/blob/main/examples/apache_combined.mtail

Рекомендуемый рабочий процесс:

1. Скопируйте один скрипт в `/etc/alligator/mtail/`.
2. Адаптируйте regex и имена метрик под формат ваших логов.
3. Зарегистрируйте его в Alligator через `mtail { name ...; script ...; }`.
