**Language / Язык:** [English](../system.md) | [Русский](system.md)

# System block

## Overview
Alligator поддерживает system-wide метрики ОС, железа и виртуальных машин.

Краткий обзор всех опций в этом context:
```
system {
    base;
    disk;
    network;
    ethtool;
    wifi;
    wireguard;
    nfs;
    zfs;
    process [nginx] [bash] [/[bash]*/];
    services [nginx.service];
    services_process [php-fpm.service];
    services_checking_users [system] [user] [login1] [login2];
    smart;
    ipmi;
    nvml;
    dcgm;
    amdgpu;
    macos_gpu;
    firewall [ipset=[entries|on]];
    cpuavg period=5;
    perf_functions freq=99 top=20 sys_percent=40;
    perf_functions [nf_hook_slow] [tcp_v4_rcv] sys_percent=40;
    packages [nginx] [alligator];
    cadvisor [option1] [option2] .. [optionN];

    pidfile /path/to/pidfile1 [/path/to/pidfile2] ... [/path/to/pidfileN];
    userprocess user1 [user2] ... [userN];
    groupprocess user1 [group2] ... [groupN];
    cgroup /cgroup1/ /[cgroup2]/ ... /[cgroupN]/;

    sysfs  /path/to/dir;
    procfs /path/to/dir;
    rundir /path/to/dir;
    usrdir /path/to/dir;
    etcdir /path/to/dir;
    ttl 10m;
    log_level off;
    add_label env:prod;
}
```

## base
Включает мониторинг базовых ресурсов ОС и железа, включая CPU, память и температуры материнской платы и компонентов. Также включаются ресурсы ОС: loadavg, openfiles, interrupts и context switches.

`load_average{type}` — EWMA ядра. В LXC это часто load **хоста**; дополнительно экспортируется `load_average{type,scope="pidns"}` — EWMA runnable+uninterruptible потоков текущего PID namespace. Также из `adjtimex`: `timex_offset_seconds`, `timex_maxerror_seconds`, `timex_sync_status` (при ошибке вызова — skip).

С `services` / `services_process` и libsystemd ≥ 221: `service_state{service,username}` — `ActiveState` числом (`0=inactive` `1=active` `2=activating` `3=deactivating` `4=failed` `5=reloading` `6=maintenance`, `-1=unknown`) и `service_restarts_total` (`NRestarts` для `.service`).

Когда ядро отдаёт PSI (`/proc/pressure/*`, Linux 4.20+), Alligator экспортирует:

- `pressure_waiting_seconds_total{resource="cpu|memory|io|irq"}` — накопленное **some** stall time (counter)
- `pressure_stalled_seconds_total{resource="cpu|memory|io|irq"}` — накопленное **full** stall time (counter)
- `pressure_waiting_avg_percent{resource,window}` / `pressure_stalled_avg_percent{resource,window}` — kernel `avg10` / `avg60` / `avg300` stall percent (`window="10|60|300"`)

`irq` — Linux 6.1+ (`/proc/pressure/irq`, обычно только **full**). Отсутствующие PSI-файлы пропускаются.

Из `/proc/vmstat` (полный dump; существующие `pgscan_total` / `pgsteal_total` сохраняются; `memory_stat` разбит на отдельные метрики):

- `vmstat_pages{stat}` — текущие page counts (`nr_*` и `*_threshold`)
- `vmstat_total{stat}` — накопительные VM events (pgfault, THP, compact, balloon, workingset, …)


Отдельные метрики paging (вместо `memory_stat`):

- `memory_pages_in_total` / `memory_pages_out_total` — pgpgin / pgpgout
- `memory_swap_in_total` / `memory_swap_out_total` — Linux pswpin/pswpout (и BSD pgswpin/pgswpout)
- `memory_page_faults_total{type="minor|major"}` — pgfault / pgmajfault
- `memory_shmem_bytes` — gauge shmem

Счётчики: `cpu_cores` / `cpu_cores_cgroup` / `cpu_cores_hw`, `filesystem_mounts`, `disk_devices`, `network_interfaces`.
FD на хосте: `file_descriptors`, `process_open_fds_sum`, `system_open_files`, `file_pipes`, `file_sockets`.
`oom_kills_total` (Linux), `time_seconds` (Unix timestamp).

Из `/proc/sys/fs` (вместе с `system_open_files` / `max_files` из `file-nr`):

- `sysctl_fs{stat}` — `inode_nr`, `inode_free_nr`, `inode_preshrink_nr`, `dentry_nr`, `dentry_unused_nr`, `dentry_age_limit`, `dentry_want_pages`, `aio_nr`, `aio_max_nr`, `dquot_nr`, `dquot_max`, `super_nr`, `super_max`

Из `/sys/kernel/mm/ksm` (пропускается, если KSM не собран в ядре; нечисловые файлы вроде `advisor_mode` игнорируются):

- `ksm{stat}` — gauges и tunables (`pages_shared`, `pages_sharing`, `pages_unshared`, `pages_volatile`, `run`, `pages_to_scan`, `max_page_sharing`, `merge_across_nodes`, `use_zero_pages`, `stable_node_chains`, `stable_node_dups`, `general_profit`, …)
- `ksm_sleep_seconds` — интервал сна сканера из `sleep_millisecs` (мс → секунды)
- `ksm_stat_total{stat}` — накопительные counters (`full_scans`, `pages_scanned`)

Из `/sys/block/zram*` (нет устройств — skip; нет per-device файла вроде `bd_stat` — skip):

- `zram_bytes{device,stat}` — размеры в байтах: `disksize`, `orig_data_size`, `compr_data_size`, `mem_used_total`, `mem_limit`, `mem_used_max`; backing-device `bd_count` / `bd_reads` / `bd_writes` (ядро отдаёт 4K-единицы, Alligator — байты)
- `zram_stat{device,stat}` — gauges: `same_pages`, `huge_pages`, `initstate`
- `zram_stat_total{device,stat}` — counters: `pages_compacted`, `huge_pages_since`, `failed_reads`, `failed_writes`, `invalid_io`, `notify_free`
- `zram_comp_algorithm{device,algorithm}` — значение `1` для активного компрессора (имя в скобках в `comp_algorithm`)

Block-layer I/O zram по-прежнему в `disk_io_bytes_total` и `disk_io_transfers_total` при `disk`. Коэффициент сжатия:

```promql
zram_bytes{stat="orig_data_size"}
/
zram_bytes{stat="compr_data_size"}
```

Дополнительно из `base`:

- `schedstat_run_seconds_total{cpu}`, `schedstat_runqueue_seconds_total{cpu}`, `schedstat_run_periods_total{cpu}` — `/proc/schedstat` (время ns→s)
- `cpu_frequency_hertz{cpu,type}` — `scaling_cur|scaling_min|scaling_max|cpuinfo_max` из sysfs cpufreq (kHz → Hz)
- `cpu_throttle_count{cpu}`, `cpu_throttle_seconds_total{cpu}` — thermal throttle, если есть
- `cpu_cstate_seconds_total{cpu,state}`, `cpu_cstate_usage_total{cpu,state}`, `cpu_cstate_disabled{cpu,state}` — C-state'ы Linux cpuidle из `/sys/devices/system/cpu/cpuN/cpuidle/stateM/` (`time` мкс → секунды, `usage`, `disable`). Нет каталога `cpuidle` (часто VM/контейнер) — skip. Драйвер/governor: `cpu_cstate_driver{driver}`, `cpu_cstate_governor{governor}`
- на bare-metal: `hwmon_power_watt{name,component,hwmon}`, `hwmon_fan_rpm{name,component,hwmon}`, `hwmon_voltage_volt{name,component,hwmon}` (`in*_input`, мВ → В) вместе с `core_temperature_celsius` (в том числе **без** `temp*_label` — Raspberry Pi `cpu_thermal` / `rp1_adc`); `hwmon_pwm`; `hwmon_alarm` (`rpi_volt` `in0_lcrit_alarm` = undervoltage сейчас); `thermal_zone_celsius` / `thermal_trip_celsius` / `cooling_device_*`; `raspberrypi_throttled*` из sysfs `get_throttled` или `vcgencmd`
- `system_product_name` / `system_serial` из device-tree — fallback, если нет DMI/SMBIOS (`/sys/class/dmi/id/product_name` или `product_serial` непустые). Не часть `get_thermal()`, работает и без DMI (Raspberry Pi), в том числе в контейнерах.

Заметки по именованию метрик:

- `system_uptime_seconds` — возраст PID 1. Classic LXC / Docker / nspawn: `/proc/uptime` — хост; из него вычитается `starttime` PID 1 из `/proc/1/stat` (тики / `USER_HZ`), если `0 < started < host_up` — это возраст контейнера. На bare-metal PID 1 стартует около boot (`starttime` ~0), берётся `/proc/uptime`. lxcfs bind-mount'ит `/proc/uptime` на возраст **контейнера** и не виртуализирует field 22 `/proc/1/stat` (тики с boot **хоста**); детект через `statfs` `FUSE_SUPER_MAGIC` на `/proc/uptime` или строку `/proc/self/mountinfo` (затем `/proc/1/mountinfo`) с mountpoint `/proc/uptime` и fstype/source `fuse.lxcfs`/`lxcfs` — тогда `/proc/uptime` как есть. `started < host_up` только clamp, чтобы мусорный starttime не дал отрицательное. Не использовать `stat(/proc/1)` atime (`noatime` → epoch).
- Семейства IPMI-метрик экспортируются в lowercase snake_case (`ipmi_*`) для согласованности с Prometheus naming.
- `interface_address` пропускает интерфейсы, чьё имя начинается с `veth` (тот же 4-символьный префикс, что у `if_receive_*` / `if_transmit_*` / `link_status`). Это снижает churn series Docker container veth. `network_interfaces` по-прежнему считает все интерфейсы, возвращаемые ОС.


## disk
Включает мониторинг disk-метрик, включая статистику файловых систем и I/O блочных устройств.

Из scrape `disk`: `lvm_lv_size_bytes{vg,lv,device}`, `lvm_lv_suspended{vg,lv,device}` — LVM volume'ы (`/sys/block/dm-*/dm/uuid` начинается с `LVM-`). NVMe SMART (время в секундах): `nvme_data_transferred_bytes_total`, `nvme_commands_total`, `nvme_controller_busy_seconds_total`, `nvme_power_on_seconds_total`, `nvme_power_cycles_total`, `nvme_power_cycles_unsafe_total`, `nvme_errors_total`, `nvme_temperature_over_threshold_seconds_total` и temperature/spare gauges. `disk_usage_bytes` включает mount'ы с fstype `zfs`.


## nfs
Опциональная статистика NFS. Не включается через `base`/`disk`.

```
system {
    nfs;
}
```

Хостовые RPC-итоги из `/proc/net/rpc/nfs` и `/proc/net/rpc/nfsd` (`nfsstat -c` / `-s`): `nfs_client_*` / `nfs_server_*`.

Per-mount статистика клиента из `/proc/self/mountstats` (node_exporter `mountstats`, Telegraf `nfsclient`). У NFSv4 много per-op series, поэтому флаг отдельный.

Читает `{procfs}/self/mountstats`. Не-NFS mount'ы пропускаются. Несколько `xprt:` (`nconnect`) суммируются по protocol (idle = min, max slots = max).

- `nfs_mount_age_seconds{export,mountpoint}`
- `nfs_mount_bytes_total{export,mountpoint,type}` — syscall / server / pages
- `nfs_mount_event_total{export,mountpoint,type}` — VFS/cache events
- `nfs_mount_transport_total{export,mountpoint,protocol,type}`
- `nfs_mount_ops_total{export,mountpoint,operation,type}` — `ops`, `trans`, `timeouts`, …
- `nfs_mount_ops_seconds_total{export,mountpoint,operation,type}` — `queue` / `rtt` / `exe` в **секундах** (в файле миллисекунды)

По умолчанию операции: `READ`, `WRITE`, `GETATTR`, `LOOKUP`, `ACCESS`, `READDIR`, `READDIRPLUS`, `COMMIT`.


## zfs
Опциональная статистика OpenZFS из `/proc/spl/kstat/zfs` (Linux SPL). Не включается через `base`/`disk`. Нет файла — skip. Без libzfs и без CLI `zpool`/`zfs`.

```
system {
    zfs;
}
```

- `zfs_arc_stat{stat}` / `zfs_arc_bytes{stat}` — ARC (hits/misses vs size/`c`)
- `zfs_zpool_state{pool,state}` — one-hot health пула (`online`, `degraded`, …)
- `zfs_dmu_tx_stat{stat}` / `zfs_zil_stat{stat}` — TXG throttle и ZIL

Per-dataset `objset-*` **не** собираются (cardinality). Смонтированные ZFS dataset'ы уже есть в `disk_usage_bytes` при `disk`.


## wifi
Опциональная nl80211-статистика станций/BSS (node_exporter `node_wifi_*`). Не включается через `network`.

```
system {
    wifi;
}
```

- `wifi_interface_frequency_hertz{ifname}`
- `wifi_station_info{ifname,bssid,ssid,mode}` — `mode`: `client` / `ad-hoc` / `unknown`
- `wifi_station_signal_dbm{ifname,mac}`, bitrate / bytes / packets / retries / beacon loss / connected / inactive

Качество WEXT остаётся в `wireless_*` при `network`. В режиме AP cardinality растёт с числом клиентов (cap 256 станций на iface). Тестовый dump: `{procfs}/net/nl80211_dump`.


## wireguard
Опциональная статистика WireGuard устройств/peers. Не включается через `network`.

```
system {
    wireguard;
}
```

Запрос Generic Netlink `WG_CMD_GET_DEVICE` заставляет ядро автозагрузить модуль `wireguard`, поэтому коллектор вынесен из `network`. Live path: genetlink family `wireguard`. Тестовый dump: `$procfs/net/wireguard_dump`.

- `wireguard_device_listen_port{device}`, `wireguard_device_peers{device}`
- `wireguard_peer_rx_bytes{device,public_key}` / `wireguard_peer_tx_bytes{device,public_key}` / `wireguard_peer_last_handshake_seconds{device,public_key}`


## ethtool
Опциональная статистика NIC (высокая кардинальность — не через `network`):

- `ethtool_std_stat_total{ifname,group,stat}` — IEEE/RMON через genetlink
- `ethtool_rmon_bucket_packets_total{ifname,direction,bucket_low,bucket_hi}`
- `ethtool_driver_stat_total{ifname,stat}` — driver counters (`ethtool -S`)


## network
Включает мониторинг сетевых интерфейсов и статистики сокетов.

`socket_listening` включает и собственные listen-сокеты alligator. Для aggregate `udp://` без `bind_address` ОС выдаёт эфемерные source ports, и кардинальность растёт с каждым scrape. Лучше задавать явный порт (например `bind_address=1112`); см. [aggregate — bind_address](aggregate.md#bind_address). Глубина accept-очереди — `socket_receive_queue_length` / `socket_receive_queue_limit`.

Из scrape `network`:

- `bonding_lacp{master,stat}` — `mode`, `ad_num_ports`, `ad_actor_key`, `ad_partner_key`, `ad_aggregator`
- `network_stat_total{proto,stat}` из `/proc/net/snmp6`
- `synproxy_stat_total{stat}` — `/proc/net/stat/synproxy`
- `wireless_quality{ifname,type}` / `wireless_discarded_total{ifname,type}` — `/proc/net/wireless` (WEXT; нет файла — skip). Трафик интерфейса остаётся в `if_receive_*_total` / `if_transmit_*_total`. SSID/bitrate/RSSI станций — опциональный [`wifi`](#wifi) (nl80211).

`if_receive_*_total`, `if_transmit_*_total`, `if_speed_bytes` и `link_status` пропускают интерфейсы, чьё имя начинается с `veth` (эфемерные пары Docker/LXC). Тот же skip по префиксу применяется к `interface_address` из `base`. Другие имена, случайно начинающиеся с `veth` (например `vethernet`), тоже пропускаются. `if_speed_bytes` — скорость линка в байтах в секунду (на Linux Mbps из sysfs/IFLA переводятся; на macOS/FreeBSD — из `ifi_baudrate` bit/s).


## process
Задаёт список процессов для проверки запущенности и сбора данных об использовании ресурсов в терминах ulimits.\
Если процессы не указаны, Alligator собирает ulimits usage для всех процессов.\
Включает метрики использования памяти, CPU, disk I/O, open files, threads и vmaps.


## services
Собирает service-level метрики для Linux systemd units.\
Проверяет, запущен ли сервис и включён ли он, и отдаёт счётчики task'ов сервиса.


## services_process
Расширенный режим scrape для Linux systemd units.\
Включает все метрики из `services` и дополнительно scrape'ит process-level метрики из cgroup сервиса.

Используйте этот режим только там, где нужно (для выбранных сервисов), потому что на сильно форкающихся сервисах может генерироваться большой объём process metrics.

Примечание: исторически `services` также включал process scraping. Это поведение перенесено в `services_process`.


## services_checking_users
Ограничивает **какие systemd scopes** обходит Alligator при сборе метрик `services` / `services_process` (`service_enabled`, `service_running`, `service_tasks_count`, `service_match`).\
Когда этот список **непустой**, сканируются только перечисленные scopes; когда **пустой или не задан**, поведение без изменений (все обычные места, включая каждый активный login под `/run/user/*`).

Записи — string tokens:

- **`system`** — каталоги system units (`/usr/lib/systemd/system/`, generator trees под `/run/systemd/`, и т.д.). Метрики для этих units используют label `username="system"`.
- **`user`** — общие user-unit trees (`/usr/lib/systemd/user/`, `/etc/systemd/user/`, …). Метрики используют label `username="user"`.
- **Любой другой token** — трактуется как **login name** (`getpwnam`). Alligator сканирует units этого пользователя под `/run/user/<uid>/systemd/user/` и `$HOME/.config/systemd/user/`. Метрики используют `username="<login>"`.

Plain config перечисляет tokens после operator, как другие system arrays:

```
system {
    services_process [httpd.service];
    services_checking_users [nobody] [system];
}
```

JSON (API или `.json` config) использует array под `system.services_checking_users`:

```json
"system": {
  "services_process": ["httpd.service"],
  "services_checking_users": ["nobody", "system"]
}
```

При каждом обычном apply конфигурации список **полностью заменяется** (не merge incrementally с устаревшими users).

**Совет:** сочетайте `services_checking_users` с `services` / `services_process`, чтобы внутри уменьшенного scan set совпадали только нужные units.


## smart
Включает сбор S.M.A.R.T. метрик.


## ipmi
Включает сбор IPMI-метрик нативными вызовами ioctl(). Для интеграции с ipmitool см. [документацию](https://github.com/alligatormon/alligator/blob/master/doc/parsers/ipmi.md)


## nvml
Собирает метрики NVIDIA GPU in-process через **NVML** (`libnvidia-ml.so`), без DCGM и `dcgm-exporter`. Только Linux.

Нужен явный путь к библиотеке в top-level блоке `modules` (как у `rpmlib` / `libvirt`). Автопоиск soname не выполняется.

```
modules {
    nvml /usr/lib64/libnvidia-ml.so.1;
}

system {
    nvml;
}
```

JSON / API:

```json
{
  "modules": { "nvml": "/usr/lib64/libnvidia-ml.so.1" },
  "system": { "nvml": {} }
}
```

Если `modules.nvml` отсутствует или библиотека не загружается/не инициализируется, scrape пропускается (с логом). **Автоматического** fallback на `nvidia-smi` нет; для CLI-пути используйте [парсер nvidia_smi](parsers/nvidia-smi.md).

Оба коллектора можно включать вместе: префиксы разные (`nvml_*` vs `nvidia_smi_*`).

Scrape идёт в libuv worker thread, чтобы вызовы NVML не блокировали event loop.

### Метрики

Префикс `nvml_`. Labels на per-GPU series: `name`, `uuid`, `serial`, `index`. Суффиксы единиц: `_bytes`, `_percent`, `_watt`, `_mhz`, `_celsius`, `_joules`.

| Метрика | Заметки |
|---------|---------|
| `nvml_gpu_count` | Число видимых GPU |
| `nvml_driver_version{version=…}` | Значение `1` |
| `nvml_device_info{…,pci_bus_id,brand}` | Значение `1` |
| `nvml_utilization_{gpu,memory,encoder,decoder}_percent` | |
| `nvml_memory_{free,used,total}_bytes` | Framebuffer |
| `nvml_temperature_{gpu,memory}_celsius` | Memory temp, если поддерживается |
| `nvml_power_usage_watt`, `nvml_power_limit{,_min,_max}_watt` | mW → W |
| `nvml_energy_consumption_joules` | Накопительно с загрузки драйвера |
| `nvml_clocks_{sm,memory,graphics,video}_mhz` | |
| `nvml_fan_speed_percent` | |
| `nvml_pcie_{tx,rx}_bytes` | Gauge последнего sample interval (KB/s → B/s) |
| `nvml_pcie_replay_total` | |
| `nvml_ecc_{corrected,uncorrected}_total` | Volatile aggregate |
| `nvml_retired_pages_{sbe,dbe}_total` | |
| `nvml_clocks_throttle_reasons` | Bitmask + boolean gauges idle / sw_power / hw_thermal / hw_power_brake |
| `nvml_mig_mode`, `nvml_persistence_mode` | `0`/`1` |
| `nvml_pstate{pstate=P0}` | Значение `1` |
| `nvml_process_used_memory_bytes{pid,process_name,type}` | `type=compute\|graphics` при поддержке |

### Соответствие полям dcgm-exporter

| Метрика Alligator | Типичное поле DCGM |
|-------------------|--------------------|
| `nvml_clocks_sm_mhz` / `nvml_clocks_memory_mhz` | `DCGM_FI_DEV_SM_CLOCK` / `MEM_CLOCK` |
| `nvml_temperature_gpu_celsius` | `DCGM_FI_DEV_GPU_TEMP` |
| `nvml_power_usage_watt` | `DCGM_FI_DEV_POWER_USAGE` |
| `nvml_energy_consumption_joules` | `DCGM_FI_DEV_TOTAL_ENERGY_CONSUMPTION` |
| `nvml_utilization_gpu_percent` | `DCGM_FI_DEV_GPU_UTIL` |
| `nvml_utilization_memory_percent` | `DCGM_FI_DEV_MEM_COPY_UTIL` |
| `nvml_memory_used_bytes` / `nvml_memory_free_bytes` | `DCGM_FI_DEV_FB_USED` / `FB_FREE` |
| `nvml_fan_speed_percent` | `DCGM_FI_DEV_FAN_SPEED` |

### Ограничения относительно DCGM

- **`DCGM_FI_PROF_*`** (SM occupancy, tensor pipe, DRAM active и т.п.) собираются через [`system { dcgm; }`](#dcgm), не через NVML.
- **XID errors** в NVML event-based; в этом коллекторе пока не экспортируются.


## dcgm
Собирает NVIDIA **profiling**-метрики in-process через embedded **DCGM** (`libdcgm.so`), без `dcgm-exporter`. Дополняет [nvml](#nvml) (health/capacity). Только Linux; обычно нужны datacenter GPU и пакеты DCGM.

Нужен явный путь к библиотеке (без auto-search soname):

```
modules {
    nvml /usr/lib64/libnvidia-ml.so.1;
    dcgm /usr/lib64/libdcgm.so.4;
}

system {
    nvml;
    dcgm;
}
```

JSON / API:

```json
{
  "modules": {
    "nvml": "/usr/lib64/libnvidia-ml.so.1",
    "dcgm": "/usr/lib64/libdcgm.so.4"
  },
  "system": { "nvml": {}, "dcgm": {} }
}
```

Alligator поднимает **embedded** DCGM host engine в manual mode, всегда watch'ит identity fields и пробует каждый PROF field отдельной watch group (~1s). Смешанные PROF groups на V100 не проходят (несовместимые counters); неподдерживаемые fields пропускаются.

Не стоит одновременно крутить alligator-embedded DCGM и `dcgm-exporter` на одних и тех же GPU без настройки — лучше один sampler.

Неподдерживаемые отдельные fields на конкретной GPU пропускаются, как у NVML.

### Установка на хосте

**1. Драйвер NVIDIA** — тот же стек, что для CUDA/GPU. NVML идёт из драйвера (`libnvidia-ml.so.1`). DCGM — **отдельный** пакет.

**2. Datacenter GPU Manager** — ставится пакет с `libdcgm.so` и profiling plugin (из исходников DCGM profiling module не собрать):

| Дистрибутив | Пакет | Путь к библиотеке (проверить на хосте) |
|-------------|-------|----------------------------------------|
| RHEL / Rocky / Alma | `datacenter-gpu-manager` | `/usr/lib64/libdcgm.so.3` или `.so.4` |
| Ubuntu / Debian | `datacenter-gpu-manager` | `/usr/lib/x86_64-linux-gnu/libdcgm.so.*` |

```bash
dnf install datacenter-gpu-manager    # RHEL
# apt install datacenter-gpu-manager  # Ubuntu
ls /usr/lib64/libdcgm.so*             # или путь из таблицы
```

В `modules.dcgm` укажите **реальный soname** на хосте. Auto-search по `LD_LIBRARY_PATH` нет.

**3. Embedded mode** — alligator вызывает `dcgmStartEmbedded`; отдельный `nv-hostengine` и `dcgm-exporter` **не нужны**.

**4. GPU**

| Класс | Ожидание |
|-------|----------|
| Tesla / datacenter (V100, A100, …) | `dcgm_profiling_available 1`, SM/DRAM/PCIe ratios |
| GeForce RTX 20/30/40 | identity + `dcgm_profiling_available 0` |
| PCIe без NVLink | `dcgm_nvlink_*` нулевые или отсутствуют |

Fields **1013–1015** — Ampere+; на V100 `Feature not supported`, нормально иметь 12/15 watches.

**5. Права** — profiling часто требует **root** или `CAP_SYS_ADMIN`. На Tesla при `dcgm_profiling_available 0` сначала проверьте права.

**6. Конфликты** — Nsight / standalone hostengine / dcgm-exporter на тех же GPU.

**7. Проверка**

```bash
dcgmi modules -l
curl -s localhost:1111 | grep dcgm_profiling_available
# в логах: dcgm: profiling watches enabled (N/15 fields)
```

После смены config — reload alligator.

### Метрики

Префикс `dcgm_`. Labels на per-GPU series: `name`, `uuid`, `serial`, `index`. Profiling ratios — 0.0–1.0 (не проценты).

| Метрика | Поле DCGM |
|---------|-----------|
| `dcgm_gpu_count` | число supported GPU |
| `dcgm_profiling_available` | `1` если PROF watches активны, иначе `0` |
| `dcgm_device_info{…,pci_bus_id}` | identity |
| `dcgm_gr_engine_active_ratio` | `DCGM_FI_PROF_GR_ENGINE_ACTIVE` (1001) |
| `dcgm_sm_active_ratio` | `DCGM_FI_PROF_SM_ACTIVE` (1002) |
| `dcgm_sm_occupancy_ratio` | `DCGM_FI_PROF_SM_OCCUPANCY` (1003) |
| `dcgm_tensor_active_ratio` | `DCGM_FI_PROF_PIPE_TENSOR_ACTIVE` (1004) |
| `dcgm_dram_active_ratio` | `DCGM_FI_PROF_DRAM_ACTIVE` (1005) |
| `dcgm_fp64_active_ratio` / `fp32` / `fp16` | 1006–1008 |
| `dcgm_pcie_{tx,rx}_bytes` | 1009–1010 |
| `dcgm_nvlink_{tx,rx}_bytes` | 1011–1012 |
| `dcgm_tensor_{imma,hmma,dfma}_active_ratio` | 1013–1015 |

### Заметки

- Пакет: **`datacenter-gpu-manager`** (см. [Установка на хосте](#установка-на-хосте)).
- Profiling даёт overhead; набор fields небольшой.
- VRAM/power/temp — `nvml`; SM/tensor/DRAM activity — `dcgm`, когда доступен.


## amdgpu
Собирает метрики AMD GPU из **amdgpu sysfs** (`/sys/class/drm/cardN/device/`), без ROCm SMI и vendor-библиотеки. Linux с драйвером `amdgpu` (Radeon и Instinct). Путь в `modules { }` не нужен.

```
system {
    amdgpu;
}
```

JSON / API:

```json
{ "system": { "amdgpu": {} } }
```

Обходит `$sysfs/class/drm/card[0-9]+` и оставляет устройства с PCI `vendor` `0x1002` или драйвером `amdgpu`. Узлы `renderD*` и коннекторы пропускаются. Отсутствующие sysfs-файлы опускаются (как в NVML). Бинарный blob `gpu_metrics` не разбирается.

`base` уже может отдавать hwmon-сенсоры amdgpu как `core_temperature_celsius`; семейство `amdgpu_*` — отдельный GPU-набор (utilization, VRAM, clocks, power).

### Метрики

Префикс `amdgpu_`. Labels на per-GPU series: `name`, `index`, `pci`, `unique_id`. Суффиксы единиц: `_bytes`, `_percent`, `_watt`, `_mhz`, `_celsius`, `_rpm`.

| Метрика | Источник |
|---------|----------|
| `amdgpu_gpu_count` | Число видимых AMD GPU |
| `amdgpu_device_info{…,vbios}` | `product_name` / PCI id, `vbios_version` |
| `amdgpu_utilization_{gpu,memory}_percent` | `gpu_busy_percent`, `mem_busy_percent` |
| `amdgpu_memory_vram_{total,used,free}_bytes` | `mem_info_vram_*` |
| `amdgpu_memory_gtt_{total,used}_bytes` | `mem_info_gtt_*` |
| `amdgpu_memory_visible_vram_{total,used}_bytes` | `mem_info_vis_vram_*` |
| `amdgpu_clocks_{sclk,mclk}_mhz` | `pp_dpm_sclk` / `pp_dpm_mclk` (текущая строка `*`), иначе hwmon `freq*_input` |
| `amdgpu_temperature_celsius{sensor=edge\|junction\|mem}` | Device hwmon `temp*_input` (миллиградусы) |
| `amdgpu_power_{average,cap}_watt` | `power1_average` / `power1_cap` (µW → W) |
| `amdgpu_fan_speed_rpm` | `fan1_input` |


## macos_gpu
Собирает метрики GPU macOS через публичные свойства **IOKit IOAccelerator**. Только Darwin. Apple Silicon (AGX) и Intel iGPU / AMD dGPU на Intel Mac, если те же ключи есть. Дополнительный путь к фреймворку не нужен; IOKit уже линкуется.

```
system {
    macos_gpu;
}
```

JSON / API:

```json
{ "system": { "macos_gpu": {} } }
```

Читает `PerformanceStatistics` (utilization, unified memory) плюс `model`, `IOClass`, `IONameMatched`, `gpu-core-count`. Приватные каналы IOReport (энергия, частота, температура GPU) не используются.

### Метрики

Префикс `macos_gpu_`. Labels на per-GPU series: `name`, `class`, `index`.

| Метрика | Заметки |
|---------|---------|
| `macos_gpu_gpu_count` | Число IOAccelerator |
| `macos_gpu_device_info{…,compat}` | `compat` — `IONameMatched` (например `gpu,t6040`) |
| `macos_gpu_utilization_{device,renderer,tiler}_percent` | Из `PerformanceStatistics` |
| `macos_gpu_memory_{alloc,in_use,in_use_driver}_bytes` | Unified/system memory (UMA на Apple Silicon) |
| `macos_gpu_memory_device_{alloc,in_use}_bytes` | Выделенная VRAM, если есть (дискретные GPU) |
| `macos_gpu_core_count` | `gpu-core-count` |
| `macos_gpu_recovery_count` | `recoveryCount` |


## firewall
Включает получение счётчиков firewall.
Дополнительный параметр 'ipset' позволяет scrape списка sets. Если указана опция 'entries', Alligator scrape'ит entries внутри ipset.


## cpuavg
Создаёт аналог loadavg в Linux только на основе использования CPU.\
Имеет одну опцию 'period', задающую период усреднения в минутах.\
Например, собранная метрика выглядит так:
```
cpu_usage_average_percent 4.326667
```


## packages
Собирает информацию об установленных в ОС пакетах системным installer'ом и дате установки.\
Можно указать список пакетов. Иначе собирается информация по всем пакетам в системе.

Alligator экспортирует:

- `package_installed` — labels `name`, `version`, `release`, `arch`; значение — время установки (Unix timestamp)
- `package_total` — общее число установленных пакетов, увиденных при scrape
- `rpmdb_load_failed` — `1`, когда данные пакетов не удалось загрузить, `0` иначе (только на RPM-based хостах)

`arch` заполняется на Debian/Ubuntu, где один и тот же пакет может быть установлен сразу для
нескольких архитектур; на остальных backend'ах метка пустая.

Пример метрики:

```
# HELP package_installed Unix timestamp when the package was installed, labeled by name, version, release and arch.
# TYPE package_installed gauge
package_installed {version="6.40", name="nmap-ncat", release="7.el7", arch=""} 1527797852
package_installed {version="1.31.3-0.2.5-1.0.4", name="nginx", release="0.4.1", arch="amd64"} 1
# HELP package_total Total number of installed packages seen during the last scrape.
# TYPE package_total gauge
package_total 842
# HELP rpmdb_load_failed 1 if the RPM package database could not be loaded during the last scrape, 0 otherwise.
# TYPE rpmdb_load_failed gauge
rpmdb_load_failed 0
```

Prometheus exposition включает строки `# HELP` и `# TYPE` для каждого metric family. Без явной регистрации `package_installed` появился бы как `# TYPE package_installed unknown` с повторением имени метрики в help text.

### RPM data source

На Linux метрики RPM-пакетов собираются одним из двух способов:

| Source | When used |
|--------|-----------|
| **rpmlib** | Настроен `modules { rpmlib <path>; }` с путём к `librpm` (например `/usr/lib64/librpm.so.9`) |
| **rpm -qa** | По умолчанию, когда `rpmlib` не настроен, или при сбое загрузки/использования библиотеки |

Автоматический поиск soname `librpm.so.*` не выполняется. Путь к библиотеке нужно задать явно, если нужен backend `rpmlib`.

Путь `rpmlib` читается из top-level блока `modules` (ключ `rpmlib`), тот же механизм, что для других dynamic libraries:

```
modules {
    rpmlib /usr/lib64/librpm.so.9;
}

system {
    packages [nginx] [alligator];
}
```

JSON / API configuration:

```json
"modules": {
  "rpmlib": "/usr/lib64/librpm.so.9"
},
"system": {
  "packages": ["nginx", "alligator"]
}
```

Когда `rpmlib` настроен, Alligator асинхронно загружает библиотеку в libuv worker thread (`uv_dlopen` / `uv_dlsym`), читает RPM database через librpm API и публикует метрики на event loop. Это не блокирует main client loop при доступе к базе.

Если `rpmlib` отсутствует, не открывается, нет нужных symbols, или iteration fails, Alligator fallback'ит на:

```
rpm -qa --queryformat '%{RPMTAG_INSTALLTIME} %{NAME} %{VERSION} %{RELEASE}\n'
```

Этот fallback совпадает с поведением на старых системах (например CentOS 7 с Berkeley DB rpmdb), где прямой доступ к librpm может быть недоступен или нежелателен.

### Logging

Выбор datasource логируется через system context logger (`carglog` на `system_carg`) на уровне **info**, когда `system.log_level` (или глобальный `log_level`) — `info` или подробнее. Типичные сообщения:

- `rpm packages datasource: rpm -qa (modules.rpmlib is not configured)` — нет модуля `rpmlib`; используется command backend
- `rpm packages datasource: rpmlib, loading library <path>` — worker запущен для настроенной библиотеки
- `rpm packages datasource: rpmlib (library: <path>)` — сбор успешен через librpm
- `rpm packages datasource: rpmlib failed, fallback to rpm -qa (library: <path>, reason: <...>)` — librpm failed; использован command fallback

Reason strings включают детали вроде ошибок `dlopen`, missing symbols или пустых iterator results.

### Источник данных на Debian/Ubuntu

На Debian/Ubuntu метрики пакетов собираются из `/var/lib/dpkg/status`, учитываются только станзы со
`Status: install ok installed` (или `hold ok installed`). `/var/lib/dpkg/available` не используется: это
легаси-кэш *доступных* в репозиториях пакетов, APT его больше не обновляет, и об установленных пакетах он
ничего не говорит. Модуль `rpmlib` применяется только на RPM-based хостах.

dpkg не хранит время установки пакета, поэтому на Debian/Ubuntu значение `package_installed` всегда
равно `1`, информацию несёт только набор меток. Иногда вместо него берут mtime файла
`/var/lib/dpkg/info/<пакет>.list`, но он перезаписывается при апгрейде и одинаков для всех пакетов на
хосте, развёрнутом из образа, поэтому здесь он не экспортируется.

## perf_functions
Выключено по умолчанию. Снимает указатели инструкций ядра через software cpu-clock и публикует листовой символ. `perf_events_total` и `perf_events_scaling_ratio` не меняются и не получают метку `function`.

```
system {
    perf_functions freq=99 top=20 sys_percent=40;
    perf_functions [nf_hook_slow] [tcp_v4_rcv] sys_percent=40;
}
```

Только Linux. Только листовые сэмплы ядра (`PERF_SAMPLE_IP`): `exclude_user=1`, `exclude_kernel=0`, `exclude_hv=1`, `exclude_idle=1`. Символы idle и halt не снимаются, в том числе когда `sys_percent` равен 0 и сборщик остаётся включённым. Нет пользовательских стеков, цепочек вызовов, ELF/DWARF, kprobe и eBPF. Счётчики общие на хост, не на CPU и не на процесс.

`freq` — частота в Гц (по умолчанию 99). `kernel.perf_event_max_sample_rate` может её отклонить; Alligator пробует меньшую частоту, пишет в лог и продолжает работу. Кольцо данных на CPU — не больше 128 страниц (около 32768 сэмплов). Размер считается на один общий съём при заданном `freq`. Если интервал не помещается, эффективная частота снижается так, чтобы интервал поместился, и эта частота пишется в лог один раз. Если съём всё равно опоздал и кольцо переполнено, пропущенные сэмплы добавляются в `perf_kernel_samples_dropped_total`, дескрипторы не закрываются и съём продолжается. `top` (по умолчанию 20) — сколько символов публикует режим обнаружения. Имена в квадратных скобках — allowlist: серия на каждое имя, включая нули, чтобы `rate()` не прыгал. Пустой allowlist публикует top N символов по числу сэмплов с момента открытия fd, а не за последний съём. Символы, выпавшие из этого рейтинга, протухают с обычным TTL. Счётчики сбрасываются, когда fd закрывается (доля ниже порога около 60 секунд или сборщик выключен); Prometheus увидит сброс счётчика.

`sys_percent` — доля поля `system` в агрегате `/proc/stat` с односекундного съёма. Это не `irq` и не `softirq`. Хост, у которого «sys» в `top` на самом деле `si`, этот сборщик не включит. Сэмплирование начинается, когда эта доля больше или равна порогу. `0` (значение по умолчанию) снимает всегда. Файловый дескриптор открывается только после порога и остаётся открытым около 60 секунд после падения доли ниже порога, затем закрывается: на простое стоимость около нуля. Дескриптор открывается на том съёме, который пересёк порог; кольцо в этот момент ещё пустое. Первые счётчики — следующий интервал, примерно один общий съём после всплеска.

Права: открытие на весь CPU (`pid = -1`), поэтому непривилегированному процессу нужно `perf_event_paranoid <= 0`. Root или `CAP_PERFMON` / `CAP_SYS_ADMIN` по-прежнему достаточно. Имена берутся из читаемого `/proc/kallsyms` (`kptr_restrict`). Счётчик `perf_events` может работать на хосте, где этот сборщик получает `EACCES` или одни нули. `/proc/kallsyms` разбирается один раз и обновляется примерно раз в минуту, не на каждом съёме. Модуль, загруженный после обновления, остаётся неразрешённым IP до следующего обновления.

Отдельный контекст `bpf { }` — kprobe и uprobe через eBPF. На Linux он собирается по умолчанию для любого типа сборки (Debug, Release и остальные), `-DENABLE_BPF=OFF` отключает сборку. Нужны Linux 5.8, `/sys/kernel/btf/vmlinux` и `CAP_BPF` вместе с `CAP_PERFMON` (или `CAP_SYS_ADMIN`). Описание: [bpf.md](../bpf.md). Серии `perf_events_total`, `perf_events_scaling_ratio` и `perf_kernel_samples_total` он не меняет.

- `perf_kernel_samples_total{function}` — листовые сэмплы, разрешённые в этот символ, с момента открытия fd (не за последний съём). Счётчик сбрасывается при закрытии fd
- `perf_kernel_samples_dropped_total` — сэмплы, которые не сохранены: IP нет в kallsyms, таблица из 8192 символов заполнена, запись `PERF_RECORD_LOST`, или окно кольца пропущено после переполнения
- `perf_kernel_sampling` — 1, пока fd открыт, иначе 0

## cadvisor
Реализует метрики из известного exporter'а CAdvisor.\

Помимо Docker/containerd/podman/LXC/systemd-nspawn, cAdvisor снимает **домены libvirt KVM/QEMU**, если задан `modules { libvirt <path>; }`. Это путь к живым CPU/памяти/диску/сети гостей OpenNebula и OpenStack на гипервизоре; парсер [opennebula](parsers/opennebula.md) даёт только выделенные значения из XML-RPC, [openstack](parsers/openstack.md) — только инвентарь Nova API.

Пример использования в конфигурационном файле:
```
system {
    cadvisor [docker=http://unix:/var/run/docker.sock:/containers/json] [log_level=info] [add_labels=collector:cadvisor];
}
```

### log\_level
Задаёт уровень логирования для этого context. Единицы для этой опции описаны в [документе](https://github.com/alligatormon/alligator/blob/master/doc/configuration.md#available-log-levels)

### add\_label
Эта опция даёт возможность добавлять extra labels.

Например, эта конфигурация добавляет два extra label для каждой метрики:
```
system {
    cadvisor add_label=label1:value1 add_label=label2:value2;
}
```

### perf_events
Выключено по умолчанию. `container_perf_events_total`, `container_perf_events_scaling_ratio`, `container_perf_uncore_events_total` и `container_perf_uncore_events_scaling_ratio` снимаются только с этой опцией. Core-события дают серию на контейнер, CPU и событие.

```
system {
    cadvisor perf_events;
}
```

`perf_events=1` и `perf_events=on` — тот же переключатель. Это не `system { perf_events; }`: тот остаётся host-коллектором счётчиков (`perf_events_total`, `perf_events_scaling_ratio`, без метки `function`). Имена функций ядра — это `perf_functions`, выше.

### docker
Задаёт endpoint docker daemon. По умолчанию `http://unix:/var/run/docker.sock:/containers/json`. TCP или TLS, например `http://127.0.0.1:2375/containers/json`, — тот же scrape `docker_labels` по сети.

Пока endpoint недоступен, alligator повторяет попытку на каждом цикле агрегатора и не пишет ошибку connect на каждом scrape. Отсутствие файла unix-сокета (`ENOENT`) видно до connect, и попытка пропускается. Существующий файл сокета ещё не означает, что daemon на месте: попытка connect идёт, а строка info о возврате пишется только после успешного connect. Отказ, таймаут, недоступность хоста или сброс соединения, а также `ENOENT`, если сокет исчез между проверкой и connect, — одна строка info, когда endpoint пропал, и одна, когда соединение снова установилось. `alligator_session_connect_ok` у `docker_labels` остаётся 0, пока connect не успешен. Ошибка прав и прочие сбои по-прежнему пишутся как error на каждой попытке. Строки info видны при уровне лога процесса не ниже info (по умолчанию `error`, и тогда их нет).

### libvirt
Опционально. Путь к `libvirt.so` в top-level блоке `modules` (как у `rpmlib` / `nvml`). Автопоиск soname не выполняется.

```
modules {
    libvirt /usr/lib64/libvirt.so.0;
}

system {
    cadvisor;
}
```

Если библиотека загрузилась, cAdvisor перечисляет домены libvirt и отдаёт `container_*` с лейблом `libvirt_id` (RSS/usage памяти, число vCPU, лимиты block I/O, статистика NIC). KVM-гости OpenNebula обычно видны как `one-<id>` ([opennebula](parsers/opennebula.md)); OpenStack — как `instance-<id>` ([openstack](parsers/openstack.md)).

Без `modules.libvirt` scrape Docker/LXC/nspawn/cgroup всё равно идёт; пропускается только API доменов libvirt.


## pidfile, userprocess, groupprocess, cgroup
Задаёт проверку процессов по pidfile, user, group или cgroup.

Пример использования в конфигурационном файле:
```
system {
    pidfile /var/run/nginx.pid;
    userprocess nginx;
    groupprocess nobody;
    cgroup /cpu/;
}
```

## sysfs, procfs, rundir, usrdir, etcdir
Позволяет переопределить control directories ОС по умолчанию — полезно для тестирования и custom-built систем.


## ttl
По умолчанию: `600` (10 минут)\
Множественное: нет\
TTL для host-метрик из `system { … }` (`system_carg`). Те же human-длительности, что у глобального `ttl` (`600`, `10m`, `840h`). По умолчанию host TTL **наследует** глобальный `ttl` (с полом **600**). `system { ttl … }` **переопределяет** это наследование для последующих обновлений глобального `ttl`. Значения ниже **600** (включая `≤ 0`) поднимаются до 600, чтобы серии медленных коллекторов (в частности `packages`, пересъём примерно раз в 5 минут) не протухали между scrape. Не влияет на `cadvisor` (отдельный carg).

```
system {
    base;
    packages;
    ttl 30m;
}
```

## log_level
По умолчанию: off\
Множественное: нет\
Задаёт уровень логирования для этого context. Единицы для этой опции описаны в [документе](https://github.com/alligatormon/alligator/blob/master/doc/configuration.md#available-log-levels)

```
system {
    base;
    log_level debug;
}
```

## add_label
Добавляет extra labels к host-метрикам из `system { … }` (CPU, disk, SMART и т. д.). Labels коллектора побеждают при коллизии ключа.

```
system {
    base;
    add_label env:prod;
}
```

## metricstransform
Тот же native block / JSON, что у [aggregate](../aggregate.md). Применяется на ingest для `system` метрик.


# Dashboard
System dashboard для Grafana + Prometheus доступен по [ссылке](https://github.com/alligatormon/alligator/tree/master/dashboards/alligator-system.json)
<img alt="Dashboard" src="../images/dashboard-system.jpg"><br>

Кроме того, dashboard cAdvisor (docker, containerd, podman, LXC, systemd-nspawn) доступен по [ссылке](https://github.com/alligatormon/alligator/tree/master/dashboards/alligator-cadvisor.json)
<img alt="Dashboard" src="../images/dashboard-cadvisor.jpg"><br>

Также dashboard firewall доступен по [ссылке](https://github.com/alligatormon/alligator/tree/master/dashboards/alligator-firewall.json)
