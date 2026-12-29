#include "main.h"
#include "metric/metric_types.h"
#include "metric/namespace.h"
#include "common/selector.h"
#include "system/linux/perf_functions.h"
#include <string.h>

int system_iface_is_veth(const char *name)
{
	return name && !strncmp(name, "veth", 4);
}

static void system_register_metric_families(context_arg *carg)
{
	if (!carg)
		return;

	/* Core host/system families. */
	namespace_metric_family_set(NULL, carg, "network_interfaces", METRIC_TYPE_GAUGE, "Number of network interfaces discovered.");
	namespace_metric_family_set(NULL, carg, "interface_address", METRIC_TYPE_GAUGE, "Interface address presence with interface/address labels.");
	namespace_metric_family_set(NULL, carg, "cpu_model", METRIC_TYPE_GAUGE, "CPU model info as labels.");
	namespace_metric_family_set(NULL, carg, "machine_arch", METRIC_TYPE_GAUGE, "Machine architecture info as labels.");
	namespace_metric_family_set(NULL, carg, "system_uptime_seconds", METRIC_TYPE_GAUGE, "System uptime in seconds.");
	namespace_metric_family_set(NULL, carg, "filesystem_mounts", METRIC_TYPE_GAUGE, "Number of mounted filesystems.");

	/* Disk/filesystem families. */
	namespace_metric_family_set(NULL, carg, "disk_usage_bytes", METRIC_TYPE_GAUGE, "Filesystem space usage in bytes by mountpoint and type.");
	namespace_metric_family_set(NULL, carg, "disk_usage_percent", METRIC_TYPE_GAUGE, "Filesystem space usage percentage by mountpoint and type.");
	namespace_metric_family_set(NULL, carg, "disk_inodes", METRIC_TYPE_GAUGE, "Filesystem inode counts by mountpoint and type.");
	namespace_metric_family_set(NULL, carg, "disk_inodes_percent", METRIC_TYPE_GAUGE, "Filesystem inode usage percentage by mountpoint and type.");
	namespace_metric_family_set(NULL, carg, "disk_filesystem", METRIC_TYPE_GAUGE, "Filesystem type marker by mountpoint and fs labels.");
	namespace_metric_family_set(NULL, carg, "disk_readonly", METRIC_TYPE_GAUGE, "Whether a filesystem mount is read-only (1) from statvfs ST_RDONLY.");
	namespace_metric_family_set(NULL, carg, "disk_io_bytes_total", METRIC_TYPE_COUNTER, "Cumulative disk I/O bytes by device and operation (read, write, free).");
	namespace_metric_family_set(NULL, carg, "disk_io_transfers_total", METRIC_TYPE_COUNTER, "Cumulative disk I/O operations by device and operation (read, write, free, discard).");
	namespace_metric_family_set(NULL, carg, "disk_io_await_seconds_total", METRIC_TYPE_COUNTER, "Cumulative disk I/O wait time in seconds by device and operation type.");
	namespace_metric_family_set(NULL, carg, "xfs_stat_total", METRIC_TYPE_COUNTER, "XFS runtime statistics by device and stat name.");
	namespace_metric_family_set(NULL, carg, "btrfs_stat_total", METRIC_TYPE_COUNTER, "Btrfs runtime statistics by filesystem UUID and stat name.");
	namespace_metric_family_set(NULL, carg, "bcache_stat_total", METRIC_TYPE_COUNTER, "Bcache statistics by UUID and stat name.");
	namespace_metric_family_set(NULL, carg, "zfs_arc_stat", METRIC_TYPE_COUNTER, "ZFS ARC cumulative counters from /proc/spl/kstat/zfs/arcstats.");
	namespace_metric_family_set(NULL, carg, "zfs_arc_bytes", METRIC_TYPE_GAUGE, "ZFS ARC size and target in bytes from /proc/spl/kstat/zfs/arcstats.");
	namespace_metric_family_set(NULL, carg, "zfs_zpool_state", METRIC_TYPE_GAUGE, "ZFS pool health one-hot gauge from /proc/spl/kstat/zfs/<pool>/state.");
	namespace_metric_family_set(NULL, carg, "zfs_dmu_tx_stat", METRIC_TYPE_COUNTER, "ZFS DMU transaction counters from /proc/spl/kstat/zfs/dmu_tx.");
	namespace_metric_family_set(NULL, carg, "zfs_zil_stat", METRIC_TYPE_COUNTER, "ZFS intent-log counters from /proc/spl/kstat/zfs/zil.");
	namespace_metric_family_set(NULL, carg, "dmmultipath_stat", METRIC_TYPE_GAUGE, "Device-mapper multipath statistics by device and type.");
	namespace_metric_family_set(NULL, carg, "tape_stat_total", METRIC_TYPE_COUNTER, "SCSI tape device statistics by device and stat name.");
	namespace_metric_family_set(NULL, carg, "disk_busy_seconds_total", METRIC_TYPE_COUNTER, "Cumulative time the disk was busy, in seconds.");
	namespace_metric_family_set(NULL, carg, "disk_model", METRIC_TYPE_GAUGE, "Disk model information as labels.");
	namespace_metric_family_set(NULL, carg, "disk_size_bytes", METRIC_TYPE_GAUGE, "Block device size in bytes.");
	namespace_metric_family_set(NULL, carg, "disk_unallocated_bytes", METRIC_TYPE_GAUGE, "Unallocated block device capacity in bytes.");
	namespace_metric_family_set(NULL, carg, "disk_devices", METRIC_TYPE_GAUGE, "Number of block devices discovered.");
	namespace_metric_family_set(NULL, carg, "nvme_data_transferred_bytes_total", METRIC_TYPE_COUNTER, "NVMe SMART data units transferred in bytes by direction.");
	namespace_metric_family_set(NULL, carg, "nvme_commands_total", METRIC_TYPE_COUNTER, "NVMe SMART host read/write command counts by direction.");
	namespace_metric_family_set(NULL, carg, "nvme_controller_busy_seconds_total", METRIC_TYPE_COUNTER, "NVMe SMART controller busy time in seconds.");
	namespace_metric_family_set(NULL, carg, "nvme_power_cycles_total", METRIC_TYPE_COUNTER, "NVMe SMART power cycle count.");
	namespace_metric_family_set(NULL, carg, "nvme_power_on_seconds_total", METRIC_TYPE_COUNTER, "NVMe SMART power-on time in seconds.");
	namespace_metric_family_set(NULL, carg, "nvme_power_cycles_unsafe_total", METRIC_TYPE_COUNTER, "NVMe SMART unsafe shutdown count.");
	namespace_metric_family_set(NULL, carg, "nvme_errors_total", METRIC_TYPE_COUNTER, "NVMe SMART media and integrity error counts by kind.");
	namespace_metric_family_set(NULL, carg, "nvme_temperature_over_threshold_seconds_total", METRIC_TYPE_COUNTER, "NVMe SMART time over temperature threshold in seconds by kind.");
	namespace_metric_family_set(NULL, carg, "nvme_temperature_celsius", METRIC_TYPE_GAUGE, "NVMe SMART temperature in Celsius by sensor.");
	namespace_metric_family_set(NULL, carg, "nvme_temperature_threshold_celsius", METRIC_TYPE_GAUGE, "NVMe temperature threshold in Celsius by kind.");
	namespace_metric_family_set(NULL, carg, "nvme_spare_available_percent", METRIC_TYPE_GAUGE, "NVMe available spare capacity percent.");
	namespace_metric_family_set(NULL, carg, "nvme_spare_threshold_percent", METRIC_TYPE_GAUGE, "NVMe available spare threshold percent.");
	namespace_metric_family_set(NULL, carg, "nvme_lifetime_wear_percent", METRIC_TYPE_GAUGE, "NVMe percentage used (lifetime wear).");
	namespace_metric_family_set(NULL, carg, "nvme_failing_endurance_group", METRIC_TYPE_GAUGE, "NVMe critical warning endurance group failing flag.");
	namespace_metric_family_set(NULL, carg, "nvme_total_namespace_count", METRIC_TYPE_GAUGE, "NVMe controller number of namespaces.");

	/* Memory/CPU/process families. */
	namespace_metric_family_set(NULL, carg, "memory_usage_bytes", METRIC_TYPE_GAUGE, "Memory usage in bytes by memory component type.");
	namespace_metric_family_set(NULL, carg, "memory_usage_hw_bytes", METRIC_TYPE_GAUGE, "Host memory counters in bytes by type.");
	namespace_metric_family_set(NULL, carg, "memory_usage_cgroup_bytes", METRIC_TYPE_GAUGE, "Cgroup memory counters in bytes by type.");
	namespace_metric_family_set(NULL, carg, "memory_usage_percent", METRIC_TYPE_GAUGE, "Memory usage percentage by type.");
	namespace_metric_family_set(NULL, carg, "memory_dimm_size_bytes", METRIC_TYPE_GAUGE, "Per-DIMM memory size in bytes by EDAC controller/channel/slot labels.");
	namespace_metric_family_set(NULL, carg, "memory_errors", METRIC_TYPE_GAUGE, "Per-DIMM memory error counters by EDAC labels and error type.");
	namespace_metric_family_set(NULL, carg, "memory_pages_in_total", METRIC_TYPE_COUNTER, "Cumulative pages paged in from disk (pgpgin).");
	namespace_metric_family_set(NULL, carg, "memory_pages_out_total", METRIC_TYPE_COUNTER, "Cumulative pages paged out to disk (pgpgout).");
	namespace_metric_family_set(NULL, carg, "memory_swap_in_total", METRIC_TYPE_COUNTER, "Cumulative pages swapped in (Linux pswpin / BSD pgswpin).");
	namespace_metric_family_set(NULL, carg, "memory_swap_out_total", METRIC_TYPE_COUNTER, "Cumulative pages swapped out (Linux pswpout / BSD pgswpout).");
	namespace_metric_family_set(NULL, carg, "memory_page_faults_total", METRIC_TYPE_COUNTER, "Cumulative host page faults by type (minor, major).");
	namespace_metric_family_set(NULL, carg, "memory_shmem_bytes", METRIC_TYPE_GAUGE, "Shared memory (shmem) size in bytes.");
	namespace_metric_family_set(NULL, carg, "load_average", METRIC_TYPE_GAUGE, "System load averages by period label.");
	namespace_metric_family_set(NULL, carg, "cpu_usage_average_percent", METRIC_TYPE_GAUGE, "Rolling average CPU usage percentage.");
	namespace_metric_family_set(NULL, carg, "cpu_time_core_seconds_total", METRIC_TYPE_COUNTER, "Cumulative CPU time in seconds by core and mode.");
	namespace_metric_family_set(NULL, carg, "cpu_time_seconds_total", METRIC_TYPE_COUNTER, "Cumulative CPU time in seconds by mode.");
	namespace_metric_family_set(NULL, carg, "cpu_time_hw_seconds_total", METRIC_TYPE_COUNTER, "Cumulative host CPU time in seconds by mode when scraped from a cgroup.");
	namespace_metric_family_set(NULL, carg, "cpu_time_hw_core_seconds_total", METRIC_TYPE_COUNTER, "Cumulative host per-core CPU time in seconds by mode when scraped from a cgroup.");
	namespace_metric_family_set(NULL, carg, "cpu_current_frequency_hertz", METRIC_TYPE_GAUGE, "Current CPU frequency in hertz by core.");
	namespace_metric_family_set(NULL, carg, "cpu_usage_calc_delta_seconds", METRIC_TYPE_GAUGE, "Elapsed wall-clock time between CPU usage calculations in seconds.");
	namespace_metric_family_set(NULL, carg, "cpu_cores", METRIC_TYPE_GAUGE, "Effective number of CPU cores available to alligator.");
	namespace_metric_family_set(NULL, carg, "cpu_cores_cgroup", METRIC_TYPE_GAUGE, "Number of CPU cores available by cgroup quota.");
	namespace_metric_family_set(NULL, carg, "cpu_cores_hw", METRIC_TYPE_GAUGE, "Number of online hardware CPU cores.");
	namespace_metric_family_set(NULL, carg, "forks_total", METRIC_TYPE_COUNTER, "Total number of forks since boot.");
	namespace_metric_family_set(NULL, carg, "context_switches_total", METRIC_TYPE_COUNTER, "Total number of context switches since boot.");
	namespace_metric_family_set(NULL, carg, "process_context_switches", METRIC_TYPE_GAUGE, "Darwin only: sum of pti_csw across all currently visible processes (ignores process_match). Gauge, not a boot counter — may drop when processes exit. type=sum|processes.");
	namespace_metric_family_set(NULL, carg, "interrupts_total", METRIC_TYPE_COUNTER, "Total number of interrupts since boot.");
	namespace_metric_family_set(NULL, carg, "interrupts_by_irq_total", METRIC_TYPE_COUNTER, "Total interrupts by interrupt code and description.");
	namespace_metric_family_set(NULL, carg, "cpu_cgroup_periods_total", METRIC_TYPE_COUNTER, "Total CPU cgroup scheduling periods.");
	namespace_metric_family_set(NULL, carg, "cpu_cgroup_throttled_periods_total", METRIC_TYPE_COUNTER, "Total throttled CPU cgroup periods.");
	namespace_metric_family_set(NULL, carg, "cpu_cgroup_throttled_seconds_total", METRIC_TYPE_COUNTER, "Total throttled CPU time in seconds.");
	namespace_metric_family_set(NULL, carg, "pressure_waiting_seconds_total", METRIC_TYPE_COUNTER, "PSI some-total stall time in seconds by resource (cpu, memory, io, irq).");
	namespace_metric_family_set(NULL, carg, "pressure_stalled_seconds_total", METRIC_TYPE_COUNTER, "PSI full-total stall time in seconds by resource (cpu, memory, io, irq).");
	namespace_metric_family_set(NULL, carg, "pressure_waiting_avg_percent", METRIC_TYPE_GAUGE, "PSI some stall average percent by resource and window (10, 60, 300).");
	namespace_metric_family_set(NULL, carg, "pressure_stalled_avg_percent", METRIC_TYPE_GAUGE, "PSI full stall average percent by resource and window (10, 60, 300).");
	namespace_metric_family_set(NULL, carg, "perf_events_total", METRIC_TYPE_COUNTER, "Host perf_event counters by event name and CPU.");
	namespace_metric_family_set(NULL, carg, "perf_events_scaling_ratio", METRIC_TYPE_GAUGE, "perf_event time_running/time_enabled scaling ratio by event and CPU.");
	namespace_metric_family_set(NULL, carg, "perf_kernel_samples_total", METRIC_TYPE_COUNTER, "Kernel leaf samples resolved to a function since the sampler fd was opened. Resets when the fd closes.");
	namespace_metric_family_set(NULL, carg, "perf_kernel_samples_dropped_total", METRIC_TYPE_COUNTER, "Kernel samples not stored: unresolved IP, symbol table full, PERF_RECORD_LOST, or a skipped ring window.");
	namespace_metric_family_set(NULL, carg, "perf_kernel_sampling", METRIC_TYPE_GAUGE, "1 while the kernel function sampler is open, 0 otherwise.");
	namespace_metric_family_set(NULL, carg, "memory_bandwidth_bytes_total", METRIC_TYPE_COUNTER, "Intel resctrl MBM byte counters by node and scope (total or local).");
	namespace_metric_family_set(NULL, carg, "vmstat_pages", METRIC_TYPE_GAUGE, "Current VM page counts from /proc/vmstat (nr_* and *_threshold keys).");
	namespace_metric_family_set(NULL, carg, "vmstat_total", METRIC_TYPE_COUNTER, "Cumulative VM event counters from /proc/vmstat by stat name.");
	namespace_metric_family_set(NULL, carg, "sysctl_fs", METRIC_TYPE_GAUGE, "Kernel filesystem sysctl values from /proc/sys/fs (inode, dentry, aio, dquot, super).");
	namespace_metric_family_set(NULL, carg, "ksm", METRIC_TYPE_GAUGE, "Kernel Samepage Merging gauges and tunables from /sys/kernel/mm/ksm by stat name.");
	namespace_metric_family_set(NULL, carg, "ksm_sleep_seconds", METRIC_TYPE_GAUGE, "KSM scan sleep interval in seconds from /sys/kernel/mm/ksm/sleep_millisecs.");
	namespace_metric_family_set(NULL, carg, "ksm_stat_total", METRIC_TYPE_COUNTER, "Cumulative KSM counters from /sys/kernel/mm/ksm (full_scans, pages_scanned).");
	namespace_metric_family_set(NULL, carg, "zram_bytes", METRIC_TYPE_GAUGE, "zram device sizes in bytes from /sys/block/zram* (disksize, orig/compr data, mem used, backing device).");
	namespace_metric_family_set(NULL, carg, "zram_stat", METRIC_TYPE_GAUGE, "zram device gauges from /sys/block/zram* (same_pages, huge_pages, initstate).");
	namespace_metric_family_set(NULL, carg, "zram_stat_total", METRIC_TYPE_COUNTER, "zram device counters from /sys/block/zram* (compacted/huge pages, failed I/O, notify_free).");
	namespace_metric_family_set(NULL, carg, "zram_comp_algorithm", METRIC_TYPE_GAUGE, "Active zram compression algorithm (value 1) from /sys/block/zram*/comp_algorithm.");
	namespace_metric_family_set(NULL, carg, "swap_device_bytes", METRIC_TYPE_GAUGE, "Swap device space in bytes by device and type (size, used, free).");
	namespace_metric_family_set(NULL, carg, "swap_device_priority", METRIC_TYPE_GAUGE, "Swap device priority from /proc/swaps.");
	namespace_metric_family_set(NULL, carg, "schedstat_run_seconds_total", METRIC_TYPE_COUNTER, "Host scheduler run time in seconds per CPU from /proc/schedstat.");
	namespace_metric_family_set(NULL, carg, "schedstat_runqueue_seconds_total", METRIC_TYPE_COUNTER, "Host scheduler runqueue wait time in seconds per CPU from /proc/schedstat.");
	namespace_metric_family_set(NULL, carg, "schedstat_run_periods_total", METRIC_TYPE_COUNTER, "Host scheduler run periods (timeslices) per CPU from /proc/schedstat.");
	namespace_metric_family_set(NULL, carg, "slabinfo_objects", METRIC_TYPE_GAUGE, "Slab cache object counts by slab name and type (active, total).");
	namespace_metric_family_set(NULL, carg, "slabinfo_object_size_bytes", METRIC_TYPE_GAUGE, "Slab cache object size in bytes by slab name.");

	namespace_metric_family_set(NULL, carg, "process_threads", METRIC_TYPE_GAUGE, "Number of threads in a process.");
	namespace_metric_family_set(NULL, carg, "process_context_switches_total", METRIC_TYPE_COUNTER, "Per-process context switches by type (total, voluntary, nonvoluntary).");
	namespace_metric_family_set(NULL, carg, "process_memory_bytes", METRIC_TYPE_GAUGE, "Process memory in bytes by type (vsz, rss, swap, lib, executable, stack, data, lock, anon, file, shmem).");
	namespace_metric_family_set(NULL, carg, "process_open_fds", METRIC_TYPE_GAUGE, "Open file descriptors per process by type (file, socket, pipe, vnode, other).");
	namespace_metric_family_set(NULL, carg, "process_cow_faults_total", METRIC_TYPE_COUNTER, "Per-process copy-on-write fault counter.");
	namespace_metric_family_set(NULL, carg, "process_status", METRIC_TYPE_GAUGE, "Process status code (platform-specific) with name and pid labels.");
	namespace_metric_family_set(NULL, carg, "process_io_bytes_total", METRIC_TYPE_COUNTER, "Per-process I/O byte counters by process and operation labels.");
	namespace_metric_family_set(NULL, carg, "process_io_chars_total", METRIC_TYPE_COUNTER, "Per-process I/O character counters by process and operation labels.");
	namespace_metric_family_set(NULL, carg, "process_io_syscalls_total", METRIC_TYPE_COUNTER, "Per-process I/O syscall counters by process and operation labels.");
	namespace_metric_family_set(NULL, carg, "process_page_faults_total", METRIC_TYPE_COUNTER, "Per-process page fault counters by process and fault type.");
	namespace_metric_family_set(NULL, carg, "process_schedstat_run_periods_total", METRIC_TYPE_COUNTER, "Per-process scheduler run period counters.");
	namespace_metric_family_set(NULL, carg, "process_schedstat_run_seconds_total", METRIC_TYPE_COUNTER, "Per-process scheduler run time in seconds.");
	namespace_metric_family_set(NULL, carg, "process_schedstat_runqueue_seconds_total", METRIC_TYPE_COUNTER, "Per-process scheduler runqueue time in seconds.");
	namespace_metric_family_set(NULL, carg, "process_vmap_count", METRIC_TYPE_GAUGE, "Per-process virtual memory map count.");
	namespace_metric_family_set(NULL, carg, "process_match", METRIC_TYPE_GAUGE, "Process match flag by process selector.");
	namespace_metric_family_set(NULL, carg, "process_uptime_seconds", METRIC_TYPE_GAUGE, "Per-process uptime in seconds.");
	namespace_metric_family_set(NULL, carg, "process_rlimit", METRIC_TYPE_GAUGE, "Process rlimit values by process and resource type.");
	namespace_metric_family_set(NULL, carg, "process_rlimit_usage", METRIC_TYPE_GAUGE, "Process rlimit usage ratio by process and resource type.");
	namespace_metric_family_set(NULL, carg, "process_vmap_usage", METRIC_TYPE_GAUGE, "Process virtual memory map usage ratio.");
	namespace_metric_family_set(NULL, carg, "process_cpu_seconds_total", METRIC_TYPE_COUNTER, "Per-process CPU time in seconds by mode.");
	namespace_metric_family_set(NULL, carg, "process_states", METRIC_TYPE_GAUGE, "Number of processes by scheduler state.");
	namespace_metric_family_set(NULL, carg, "task_states", METRIC_TYPE_GAUGE, "Number of tasks (threads) by scheduler state from /proc/<pid>/task/*/stat.");
	namespace_metric_family_set(NULL, carg, "tasks_total", METRIC_TYPE_GAUGE, "Total number of tasks.");
	namespace_metric_family_set(NULL, carg, "tasks_usage", METRIC_TYPE_GAUGE, "Task limit usage percentage.");
	namespace_metric_family_set(NULL, carg, "tasks_max", METRIC_TYPE_GAUGE, "Maximum number of tasks allowed by the kernel.");
	namespace_metric_family_set(NULL, carg, "processes_total", METRIC_TYPE_GAUGE, "Total number of processes.");
	namespace_metric_family_set(NULL, carg, "processes", METRIC_TYPE_GAUGE, "Total number of processes.");
	namespace_metric_family_set(NULL, carg, "processes_max", METRIC_TYPE_GAUGE, "Maximum number of processes allowed by the kernel.");
	namespace_metric_family_set(NULL, carg, "processes_usage", METRIC_TYPE_GAUGE, "PID limit usage percentage.");
	namespace_metric_family_set(NULL, carg, "file_descriptors", METRIC_TYPE_GAUGE, "Total number of open file descriptors on the host.");
	namespace_metric_family_set(NULL, carg, "process_open_fds_sum", METRIC_TYPE_GAUGE, "Sum of open file descriptors across processes.");
	namespace_metric_family_set(NULL, carg, "system_open_files", METRIC_TYPE_GAUGE, "Allocated file handles from /proc/sys/fs/file-nr.");
	namespace_metric_family_set(NULL, carg, "file_pipes", METRIC_TYPE_GAUGE, "Total number of open pipes on the host.");
	namespace_metric_family_set(NULL, carg, "file_sockets", METRIC_TYPE_GAUGE, "Total number of open sockets on the host.");
	namespace_metric_family_set(NULL, carg, "oom_kills_total", METRIC_TYPE_COUNTER, "Cumulative OOM killer invocations (Linux).");
	namespace_metric_family_set(NULL, carg, "max_files", METRIC_TYPE_GAUGE, "Maximum number of file descriptors allowed by the kernel.");
	namespace_metric_family_set(NULL, carg, "max_files_per_proc", METRIC_TYPE_GAUGE, "Maximum open files per process.");
	namespace_metric_family_set(NULL, carg, "max_sockets", METRIC_TYPE_GAUGE, "Maximum number of sockets allowed by the kernel.");
	namespace_metric_family_set(NULL, carg, "swap_usage", METRIC_TYPE_GAUGE, "Swap space in kilobytes by usage type.");
	namespace_metric_family_set(NULL, carg, "vm_faults_total", METRIC_TYPE_COUNTER, "Total VM page faults since boot. FreeBSD: vm.stats.vm.v_vm_faults. Linux: /proc/vmstat pgfault. Darwin: host_statistics64 faults.");
	namespace_metric_family_set(NULL, carg, "io_faults_total", METRIC_TYPE_COUNTER, "Total VM I/O faults since boot. FreeBSD: vm.stats.vm.v_io_faults. Linux: /proc/vmstat pgmajfault. Darwin: host pageouts used as proxy (no v_io_faults OID); same value also labeled vmstat_total{stat=pgmajfault}.");
	namespace_metric_family_set(NULL, carg, "vforks_total", METRIC_TYPE_COUNTER, "Total vfork operations since boot.");
	namespace_metric_family_set(NULL, carg, "rforks_total", METRIC_TYPE_COUNTER, "Total rfork operations since boot.");
	namespace_metric_family_set(NULL, carg, "system_calls_total", METRIC_TYPE_COUNTER, "Total system calls since boot.");
	namespace_metric_family_set(NULL, carg, "kernel_version", METRIC_TYPE_GAUGE, "Kernel version marker with version and platform labels.");
	namespace_metric_family_set(NULL, carg, "btmp_file_size_bytes", METRIC_TYPE_GAUGE, "Current btmp file size in bytes.");
	namespace_metric_family_set(NULL, carg, "buddyinfo_count", METRIC_TYPE_GAUGE, "Free memory blocks by NUMA node, zone, and order.");
	namespace_metric_family_set(NULL, carg, "numa_stat", METRIC_TYPE_GAUGE, "NUMA statistics by node and metric type.");
	namespace_metric_family_set(NULL, carg, "os_distribution", METRIC_TYPE_GAUGE, "Operating system distribution information as labels.");
	namespace_metric_family_set(NULL, carg, "pgscan_total", METRIC_TYPE_COUNTER, "Total page scan events from vmstat by scan type.");
	namespace_metric_family_set(NULL, carg, "pgsteal_total", METRIC_TYPE_COUNTER, "Total page steal events from vmstat by steal type.");

	/* Network families. */
	namespace_metric_family_set(NULL, carg, "if_receive_bytes_total", METRIC_TYPE_COUNTER, "Total bytes received by network interface.");
	namespace_metric_family_set(NULL, carg, "if_receive_packets_total", METRIC_TYPE_COUNTER, "Total packets received by network interface.");
	namespace_metric_family_set(NULL, carg, "if_receive_errs_total", METRIC_TYPE_COUNTER, "Total receive errors by network interface.");
	namespace_metric_family_set(NULL, carg, "if_receive_drop_total", METRIC_TYPE_COUNTER, "Total receive drops by network interface.");
	namespace_metric_family_set(NULL, carg, "if_receive_fifo_total", METRIC_TYPE_COUNTER, "Total receive FIFO errors by network interface.");
	namespace_metric_family_set(NULL, carg, "if_receive_frame_total", METRIC_TYPE_COUNTER, "Total receive frame errors by network interface.");
	namespace_metric_family_set(NULL, carg, "if_receive_compressed_total", METRIC_TYPE_COUNTER, "Total compressed packets received by network interface.");
	namespace_metric_family_set(NULL, carg, "if_receive_multicast_total", METRIC_TYPE_COUNTER, "Total multicast packets received by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_bytes_total", METRIC_TYPE_COUNTER, "Total bytes transmitted by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_packets_total", METRIC_TYPE_COUNTER, "Total packets transmitted by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_errs_total", METRIC_TYPE_COUNTER, "Total transmit errors by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_drop_total", METRIC_TYPE_COUNTER, "Total transmit drops by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_fifo_total", METRIC_TYPE_COUNTER, "Total transmit FIFO errors by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_collisions_total", METRIC_TYPE_COUNTER, "Total transmit collisions by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_carrier_total", METRIC_TYPE_COUNTER, "Total transmit carrier errors by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_compressed_total", METRIC_TYPE_COUNTER, "Total compressed packets transmitted by network interface.");
	namespace_metric_family_set(NULL, carg, "if_transmit_multicast_total", METRIC_TYPE_COUNTER, "Total multicast packets transmitted by network interface.");
	namespace_metric_family_set(NULL, carg, "if_noproto_total", METRIC_TYPE_COUNTER, "Total packets dropped for unknown protocol by network interface.");
	namespace_metric_family_set(NULL, carg, "interface_stats", METRIC_TYPE_GAUGE, "Network interface statistics by interface and stat type.");
	namespace_metric_family_set(NULL, carg, "network_stat_total", METRIC_TYPE_COUNTER, "Total network stack statistics from /proc/net/netstat by protocol and stat labels.");
	namespace_metric_family_set(NULL, carg, "softnet_processed_total", METRIC_TYPE_COUNTER, "Softnet processed packets per CPU from /proc/net/softnet_stat.");
	namespace_metric_family_set(NULL, carg, "softnet_dropped_total", METRIC_TYPE_COUNTER, "Softnet dropped packets per CPU from /proc/net/softnet_stat.");
	namespace_metric_family_set(NULL, carg, "softnet_times_squeezed_total", METRIC_TYPE_COUNTER, "Softnet times_squeezed events per CPU from /proc/net/softnet_stat.");
	namespace_metric_family_set(NULL, carg, "sockstat_sockets_used", METRIC_TYPE_GAUGE, "Total sockets in use from /proc/net/sockstat.");
	namespace_metric_family_set(NULL, carg, "sockstat_stat_total", METRIC_TYPE_GAUGE, "Socket statistics by protocol and stat name from /proc/net/sockstat and /proc/net/sockstat6.");
	namespace_metric_family_set(NULL, carg, "tcp_mem_pages", METRIC_TYPE_GAUGE, "TCP memory limit in pages from /proc/sys/net/ipv4/tcp_mem by type (min, pressure, max).");
	namespace_metric_family_set(NULL, carg, "qdisc_bytes_total", METRIC_TYPE_COUNTER, "Root qdisc transmitted bytes by device and kind from RTM_GETQDISC.");
	namespace_metric_family_set(NULL, carg, "qdisc_packets_total", METRIC_TYPE_COUNTER, "Root qdisc transmitted packets by device and kind from RTM_GETQDISC.");
	namespace_metric_family_set(NULL, carg, "qdisc_drops_total", METRIC_TYPE_COUNTER, "Root qdisc dropped packets by device and kind from RTM_GETQDISC.");
	namespace_metric_family_set(NULL, carg, "qdisc_requeues_total", METRIC_TYPE_COUNTER, "Root qdisc requeues by device and kind from RTM_GETQDISC.");
	namespace_metric_family_set(NULL, carg, "qdisc_overlimits_total", METRIC_TYPE_COUNTER, "Root qdisc overlimits by device and kind from RTM_GETQDISC.");
	namespace_metric_family_set(NULL, carg, "qdisc_queue_length", METRIC_TYPE_GAUGE, "Root qdisc current queue length by device and kind from RTM_GETQDISC.");
	namespace_metric_family_set(NULL, carg, "qdisc_backlog_bytes", METRIC_TYPE_GAUGE, "Root qdisc backlog in bytes by device and kind from RTM_GETQDISC.");
	namespace_metric_family_set(NULL, carg, "dcb_pfc_sent_total", METRIC_TYPE_COUNTER, "IEEE DCB PFC pause frames sent by device and priority.");
	namespace_metric_family_set(NULL, carg, "dcb_pfc_received_total", METRIC_TYPE_COUNTER, "IEEE DCB PFC pause frames received by device and priority.");
	namespace_metric_family_set(NULL, carg, "wireless_quality", METRIC_TYPE_GAUGE, "Wireless Extensions quality from /proc/net/wireless (status, link, level dBm, noise dBm).");
	namespace_metric_family_set(NULL, carg, "wireless_discarded_total", METRIC_TYPE_COUNTER, "Wireless discarded / missed packets from /proc/net/wireless (nwid, crypt, frag, retry, misc, beacon).");
	namespace_metric_family_set(NULL, carg, "wifi_interface_frequency_hertz", METRIC_TYPE_GAUGE, "nl80211 interface operating frequency in hertz.");
	namespace_metric_family_set(NULL, carg, "wifi_station_info", METRIC_TYPE_GAUGE, "BSS labels (bssid, ssid, mode): AP from nl80211 GET_INTERFACE, client/ad-hoc from GET_SCAN.");
	namespace_metric_family_set(NULL, carg, "wifi_station_signal_dbm", METRIC_TYPE_GAUGE, "Station RSSI in dBm from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_receive_bytes_total", METRIC_TYPE_COUNTER, "Station receive bytes from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_transmit_bytes_total", METRIC_TYPE_COUNTER, "Station transmit bytes from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_receive_packets_total", METRIC_TYPE_COUNTER, "Station receive packets from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_transmit_packets_total", METRIC_TYPE_COUNTER, "Station transmit packets from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_transmit_retries_total", METRIC_TYPE_COUNTER, "Station transmit retries from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_transmit_failed_total", METRIC_TYPE_COUNTER, "Station transmit failures from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_beacon_loss_total", METRIC_TYPE_COUNTER, "Station beacon loss count from nl80211.");
	namespace_metric_family_set(NULL, carg, "wifi_station_connected_seconds_total", METRIC_TYPE_COUNTER, "Seconds the station has been connected.");
	namespace_metric_family_set(NULL, carg, "wifi_station_inactive_seconds", METRIC_TYPE_GAUGE, "Seconds since last station activity.");
	namespace_metric_family_set(NULL, carg, "wifi_station_receive_bits_per_second", METRIC_TYPE_GAUGE, "Station receive bitrate in bits per second.");
	namespace_metric_family_set(NULL, carg, "wifi_station_transmit_bits_per_second", METRIC_TYPE_GAUGE, "Station transmit bitrate in bits per second.");
	namespace_metric_family_set(NULL, carg, "bonding_slaves", METRIC_TYPE_GAUGE, "Bonding interface slave counts by master and type (total, active).");
	namespace_metric_family_set(NULL, carg, "bonding_lacp", METRIC_TYPE_GAUGE, "Bonding LACP attributes by master and stat name.");
	namespace_metric_family_set(NULL, carg, "hugepages_total", METRIC_TYPE_GAUGE, "HugeTLB page count from meminfo HugePages_Total.");
	namespace_metric_family_set(NULL, carg, "hugepages_free", METRIC_TYPE_GAUGE, "HugeTLB free page count from meminfo HugePages_Free.");
	namespace_metric_family_set(NULL, carg, "hugepages_rsvd", METRIC_TYPE_GAUGE, "HugeTLB reserved page count from meminfo HugePages_Rsvd.");
	namespace_metric_family_set(NULL, carg, "hugepages_surp", METRIC_TYPE_GAUGE, "HugeTLB surplus page count from meminfo HugePages_Surp.");
	namespace_metric_family_set(NULL, carg, "hugepages_size_bytes", METRIC_TYPE_GAUGE, "Default huge page size in bytes from meminfo Hugepagesize.");
	namespace_metric_family_set(NULL, carg, "anon_hugepages_bytes", METRIC_TYPE_GAUGE, "Anonymous transparent huge pages in bytes.");
	namespace_metric_family_set(NULL, carg, "hugepages_nr", METRIC_TYPE_GAUGE, "HugeTLB page counts by size and type from sysfs.");
	namespace_metric_family_set(NULL, carg, "synproxy_stat_total", METRIC_TYPE_COUNTER, "Netfilter SYNPROXY counters from /proc/net/stat/synproxy.");
	namespace_metric_family_set(NULL, carg, "raid_part", METRIC_TYPE_GAUGE, "MD RAID member device presence by array and device.");
	namespace_metric_family_set(NULL, carg, "raid_configuration", METRIC_TYPE_GAUGE, "MD RAID array configuration marker by array, status, and level.");
	namespace_metric_family_set(NULL, carg, "raid_size_bytes", METRIC_TYPE_GAUGE, "MD RAID array size in bytes.");
	namespace_metric_family_set(NULL, carg, "raid_devices", METRIC_TYPE_GAUGE, "MD RAID device counts by array and type (current, full).");
	namespace_metric_family_set(NULL, carg, "raid_status", METRIC_TYPE_GAUGE, "MD RAID healthy status (1=ok).");
	namespace_metric_family_set(NULL, carg, "raid_rebuild_percent", METRIC_TYPE_GAUGE, "MD RAID rebuild/resync percent complete.");
	namespace_metric_family_set(NULL, carg, "raid_rebuild_finish_seconds", METRIC_TYPE_GAUGE, "Estimated MD RAID rebuild remaining time in seconds.");
	namespace_metric_family_set(NULL, carg, "raid_rebuild_speed_bytes", METRIC_TYPE_GAUGE, "MD RAID rebuild speed in bytes per second.");
	namespace_metric_family_set(NULL, carg, "cpu_frequency_hertz", METRIC_TYPE_GAUGE, "CPU frequency in hertz from cpufreq sysfs by cpu and type.");
	namespace_metric_family_set(NULL, carg, "cpu_throttle_count", METRIC_TYPE_COUNTER, "CPU thermal throttle event count by cpu.");
	namespace_metric_family_set(NULL, carg, "cpu_throttle_seconds_total", METRIC_TYPE_COUNTER, "CPU thermal throttle time in seconds by cpu.");
	namespace_metric_family_set(NULL, carg, "cpu_cstate_seconds_total", METRIC_TYPE_COUNTER, "Time spent in a CPU idle C-state in seconds from cpuidle sysfs time (microseconds).");
	namespace_metric_family_set(NULL, carg, "cpu_cstate_usage_total", METRIC_TYPE_COUNTER, "Number of times a CPU entered an idle C-state from cpuidle sysfs usage.");
	namespace_metric_family_set(NULL, carg, "cpu_cstate_disabled", METRIC_TYPE_GAUGE, "Whether a CPU idle C-state is disabled (1) from cpuidle sysfs disable.");
	namespace_metric_family_set(NULL, carg, "cpu_cstate_driver", METRIC_TYPE_GAUGE, "Active cpuidle driver name from /sys/devices/system/cpu/cpuidle/current_driver.");
	namespace_metric_family_set(NULL, carg, "cpu_cstate_governor", METRIC_TYPE_GAUGE, "Active cpuidle governor from /sys/devices/system/cpu/cpuidle/current_governor.");
	namespace_metric_family_set(NULL, carg, "hwmon_power_watt", METRIC_TYPE_GAUGE, "hwmon power sensor reading in watts.");
	namespace_metric_family_set(NULL, carg, "hwmon_fan_rpm", METRIC_TYPE_GAUGE, "hwmon fan speed in RPM.");
	namespace_metric_family_set(NULL, carg, "hwmon_voltage_volt", METRIC_TYPE_GAUGE, "hwmon voltage sensor reading in volts.");
	namespace_metric_family_set(NULL, carg, "hwmon_pwm", METRIC_TYPE_GAUGE, "hwmon PWM duty (0-255) from pwmN.");
	namespace_metric_family_set(NULL, carg, "hwmon_alarm", METRIC_TYPE_GAUGE, "hwmon alarm flag (1=active) by channel and alarm kind.");
	namespace_metric_family_set(NULL, carg, "thermal_zone_celsius", METRIC_TYPE_GAUGE, "Thermal zone temperature in Celsius from /sys/class/thermal.");
	namespace_metric_family_set(NULL, carg, "thermal_trip_celsius", METRIC_TYPE_GAUGE, "Thermal zone trip point in Celsius.");
	namespace_metric_family_set(NULL, carg, "cooling_device_state", METRIC_TYPE_GAUGE, "Current cooling-device state from /sys/class/thermal.");
	namespace_metric_family_set(NULL, carg, "cooling_device_max", METRIC_TYPE_GAUGE, "Maximum cooling-device state from /sys/class/thermal.");
	namespace_metric_family_set(NULL, carg, "raspberrypi_throttled", METRIC_TYPE_GAUGE, "Raspberry Pi firmware throttle bitmask from get_throttled or vcgencmd.");
	namespace_metric_family_set(NULL, carg, "raspberrypi_throttled_now", METRIC_TYPE_GAUGE, "1 if a Raspberry Pi throttle reason is active now.");
	namespace_metric_family_set(NULL, carg, "raspberrypi_throttled_occurred", METRIC_TYPE_GAUGE, "1 if a Raspberry Pi throttle reason has occurred since boot.");
	namespace_metric_family_set(NULL, carg, "lvm_lv_size_bytes", METRIC_TYPE_GAUGE, "LVM logical volume size in bytes from device-mapper sysfs.");
	namespace_metric_family_set(NULL, carg, "lvm_lv_suspended", METRIC_TYPE_GAUGE, "Whether an LVM logical volume is suspended.");
	namespace_metric_family_set(NULL, carg, "wireguard_device_listen_port", METRIC_TYPE_GAUGE, "WireGuard device listen port.");
	namespace_metric_family_set(NULL, carg, "wireguard_device_peers", METRIC_TYPE_GAUGE, "Number of WireGuard peers on a device.");
	namespace_metric_family_set(NULL, carg, "wireguard_peer_rx_bytes", METRIC_TYPE_COUNTER, "WireGuard peer receive bytes.");
	namespace_metric_family_set(NULL, carg, "wireguard_peer_tx_bytes", METRIC_TYPE_COUNTER, "WireGuard peer transmit bytes.");
	namespace_metric_family_set(NULL, carg, "wireguard_peer_last_handshake_seconds", METRIC_TYPE_GAUGE, "Unix timestamp of last WireGuard peer handshake.");
	namespace_metric_family_set(NULL, carg, "arp_entries", METRIC_TYPE_GAUGE, "ARP table entry count by network device.");
	namespace_metric_family_set(NULL, carg, "ipvs_stat_total", METRIC_TYPE_COUNTER, "IPVS aggregate statistics from /proc/net/ip_vs_stats.");
	namespace_metric_family_set(NULL, carg, "infiniband_stat_total", METRIC_TYPE_COUNTER, "InfiniBand port counter from sysfs.");
	namespace_metric_family_set(NULL, carg, "infiniband_port_state", METRIC_TYPE_GAUGE, "InfiniBand port logical state from sysfs state (integer before colon).");
	namespace_metric_family_set(NULL, carg, "infiniband_port_phys_state", METRIC_TYPE_GAUGE, "InfiniBand port physical state from sysfs phys_state (integer before colon).");
	namespace_metric_family_set(NULL, carg, "fibrechannel_stat_total", METRIC_TYPE_COUNTER, "Fibre Channel host statistics from sysfs.");
	namespace_metric_family_set(NULL, carg, "ethtool_std_stat_total", METRIC_TYPE_COUNTER, "Standard IEEE/RMON NIC statistics from ethtool genetlink (Linux 5.8+).");
	namespace_metric_family_set(NULL, carg, "ethtool_rmon_bucket_packets_total", METRIC_TYPE_COUNTER, "RMON packet-size histogram bucket packet counts from ethtool genetlink.");
	namespace_metric_family_set(NULL, carg, "ethtool_driver_stat_total", METRIC_TYPE_COUNTER, "Driver-defined NIC statistics from ethtool ioctl (ethtool -S).");
	namespace_metric_family_set(NULL, carg, "nfs_mount_age_seconds", METRIC_TYPE_GAUGE, "Age of an NFS mount in seconds from /proc/self/mountstats.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_info", METRIC_TYPE_GAUGE, "NFS mount presence (value 1) with export, mountpoint, and protocol labels.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_bytes_total", METRIC_TYPE_COUNTER, "NFS mount byte and page counters from mountstats bytes: by type.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_event_total", METRIC_TYPE_COUNTER, "NFS mount VFS/cache event counters from mountstats events: by type.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_transport_total", METRIC_TYPE_COUNTER, "NFS RPC transport counters from mountstats xprt: by protocol and type.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_transport_idle_seconds", METRIC_TYPE_GAUGE, "Seconds since last RPC traffic on an NFS mount transport.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_transport_max_slots", METRIC_TYPE_GAUGE, "Maximum simultaneous NFS RPC slots used on a mount transport.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_ops_total", METRIC_TYPE_COUNTER, "NFS per-operation request/transmission/byte/error counters from mountstats.");
	namespace_metric_family_set(NULL, carg, "nfs_mount_ops_seconds_total", METRIC_TYPE_COUNTER, "NFS per-operation cumulative queue/RTT/execute time in seconds from mountstats.");
	namespace_metric_family_set(NULL, carg, "if_speed_bytes", METRIC_TYPE_GAUGE, "Network interface speed in bytes per second.");
	namespace_metric_family_set(NULL, carg, "if_up", METRIC_TYPE_GAUGE, "Network interface administrative state.");
	namespace_metric_family_set(NULL, carg, "if_duplex", METRIC_TYPE_GAUGE, "Network interface duplex mode marker.");
	namespace_metric_family_set(NULL, carg, "link_status", METRIC_TYPE_GAUGE, "Network interface link state.");
	namespace_metric_family_set(NULL, carg, "port_usage_count", METRIC_TYPE_GAUGE, "Port usage count by protocol and port labels.");
	namespace_metric_family_set(NULL, carg, "udp_entrypoint_read_total", METRIC_TYPE_COUNTER, "Total UDP datagrams read by entrypoint.");

	/* Conntrack/firewall families. */
	namespace_metric_family_set(NULL, carg, "conntrack_max", METRIC_TYPE_GAUGE, "Maximum conntrack entries.");
	namespace_metric_family_set(NULL, carg, "conntrack_count", METRIC_TYPE_GAUGE, "Current conntrack entries.");
	namespace_metric_family_set(NULL, carg, "conntrack_usage", METRIC_TYPE_GAUGE, "Conntrack usage percentage.");
	namespace_metric_family_set(NULL, carg, "softirq_total", METRIC_TYPE_COUNTER, "Total softirq events.");
	namespace_metric_family_set(NULL, carg, "softirq_stat_total", METRIC_TYPE_COUNTER, "Softirq events per CPU and type from /proc/softirqs.");
	namespace_metric_family_set(NULL, carg, "entropy_available_bits", METRIC_TYPE_GAUGE, "Kernel entropy pool available bits.");
	namespace_metric_family_set(NULL, carg, "entropy_pool_size_bits", METRIC_TYPE_GAUGE, "Kernel entropy pool size in bits.");
	namespace_metric_family_set(NULL, carg, "selinux_enabled", METRIC_TYPE_GAUGE, "Whether SELinux is enabled (1) or not (0).");
	namespace_metric_family_set(NULL, carg, "selinux_enforce_mode", METRIC_TYPE_GAUGE, "SELinux enforce mode from /sys/fs/selinux/enforce.");
	namespace_metric_family_set(NULL, carg, "watchdog_stat", METRIC_TYPE_GAUGE, "Hardware watchdog statistics by device and type.");
	namespace_metric_family_set(NULL, carg, "rapl_energy_joules_total", METRIC_TYPE_COUNTER, "RAPL energy counter in joules by zone.");
	namespace_metric_family_set(NULL, carg, "zoneinfo_stat_total", METRIC_TYPE_GAUGE, "NUMA zone memory statistics from /proc/zoneinfo.");
	namespace_metric_family_set(NULL, carg, "numa_meminfo_bytes", METRIC_TYPE_GAUGE, "Per-NUMA-node meminfo values in bytes.");
	namespace_metric_family_set(NULL, carg, "numa_node_stat_total", METRIC_TYPE_COUNTER, "Per-NUMA-node statistics from numastat.");
	namespace_metric_family_set(NULL, carg, "time_seconds", METRIC_TYPE_GAUGE, "Current Unix timestamp in seconds.");
	namespace_metric_family_set(NULL, carg, "core_temperature_celsius", METRIC_TYPE_GAUGE, "Core/component temperature in degrees Celsius by sensor labels.");
	namespace_metric_family_set(NULL, carg, "firewall_packets_total", METRIC_TYPE_COUNTER, "Total firewall packets by chain/rule labels.");
	namespace_metric_family_set(NULL, carg, "firewall_bytes_total", METRIC_TYPE_COUNTER, "Total firewall bytes by chain/rule labels.");
	namespace_metric_family_set(NULL, carg, "firewall_up", METRIC_TYPE_GAUGE, "Whether the host firewall backend is operational (1) or not (0).");
	namespace_metric_family_set(NULL, carg, "firewall_ipset_update_error", METRIC_TYPE_COUNTER, "Total ipset update errors.");
	namespace_metric_family_set(NULL, carg, "firewall_iptables_update_error", METRIC_TYPE_COUNTER, "Total iptables update errors.");
	namespace_metric_family_set(NULL, carg, "firewall_iptables_update_rules", METRIC_TYPE_COUNTER, "Total iptables rules update operations.");
	namespace_metric_family_set(NULL, carg, "nfset_addresses", METRIC_TYPE_GAUGE, "Addresses in an nftables set.");
	namespace_metric_family_set(NULL, carg, "nfset_ports", METRIC_TYPE_GAUGE, "Ports in an nftables set.");
	namespace_metric_family_set(NULL, carg, "systemd_scopes_count", METRIC_TYPE_GAUGE, "Count of discovered systemd scopes by type.");
	namespace_metric_family_set(NULL, carg, "utmp_logged_in_timestamp_seconds", METRIC_TYPE_GAUGE, "Login timestamp from utmp records in Unix seconds.");
	namespace_metric_family_set(NULL, carg, "system_manufacturer", METRIC_TYPE_GAUGE, "System manufacturer information as labels.");
	namespace_metric_family_set(NULL, carg, "system_product_name", METRIC_TYPE_GAUGE, "System product name information as labels.");
	namespace_metric_family_set(NULL, carg, "system_serial", METRIC_TYPE_GAUGE, "System serial information as labels.");
	namespace_metric_family_set(NULL, carg, "system_version", METRIC_TYPE_GAUGE, "System version information as labels.");
	namespace_metric_family_set(NULL, carg, "baseboard_manufacturer", METRIC_TYPE_GAUGE, "Baseboard manufacturer information as labels.");
	namespace_metric_family_set(NULL, carg, "baseboard_product_name", METRIC_TYPE_GAUGE, "Baseboard product name information as labels.");
	namespace_metric_family_set(NULL, carg, "baseboard_version", METRIC_TYPE_GAUGE, "Baseboard version information as labels.");
	namespace_metric_family_set(NULL, carg, "baseboard_serial", METRIC_TYPE_GAUGE, "Baseboard serial number information as labels.");
	namespace_metric_family_set(NULL, carg, "baseboard_asset_tag", METRIC_TYPE_GAUGE, "Baseboard asset tag information as labels.");
	namespace_metric_family_set(NULL, carg, "baseboard_location", METRIC_TYPE_GAUGE, "Baseboard location information as labels.");
	namespace_metric_family_set(NULL, carg, "bios_vendor", METRIC_TYPE_GAUGE, "BIOS vendor information as labels.");
	namespace_metric_family_set(NULL, carg, "bios_version", METRIC_TYPE_GAUGE, "BIOS version information as labels.");
	namespace_metric_family_set(NULL, carg, "chassis_manufacturer", METRIC_TYPE_GAUGE, "Chassis manufacturer information as labels.");
	namespace_metric_family_set(NULL, carg, "chassis_type", METRIC_TYPE_GAUGE, "Chassis type marker as labels.");
	namespace_metric_family_set(NULL, carg, "chassis_version", METRIC_TYPE_GAUGE, "Chassis version information as labels.");
	namespace_metric_family_set(NULL, carg, "chassis_serial", METRIC_TYPE_GAUGE, "Chassis serial number information as labels.");
	namespace_metric_family_set(NULL, carg, "chassis_asset_tag", METRIC_TYPE_GAUGE, "Chassis asset tag information as labels.");
	namespace_metric_family_set(NULL, carg, "memory_module_size_bytes", METRIC_TYPE_GAUGE, "Memory module size in bytes by module/device labels.");
	namespace_metric_family_set(NULL, carg, "memory_module_speed_mts", METRIC_TYPE_GAUGE, "Memory module speed in MT/s by module/device labels.");
	namespace_metric_family_set(NULL, carg, "processor_core_count", METRIC_TYPE_GAUGE, "Processor core count by processor labels.");
	namespace_metric_family_set(NULL, carg, "processor_core_enabled", METRIC_TYPE_GAUGE, "Processor enabled core count by processor labels.");
	namespace_metric_family_set(NULL, carg, "processor_current_frequency_hertz", METRIC_TYPE_GAUGE, "Processor current frequency in hertz by processor labels.");
	namespace_metric_family_set(NULL, carg, "processor_external_clock_hertz", METRIC_TYPE_GAUGE, "Processor external clock in hertz by processor labels.");
	namespace_metric_family_set(NULL, carg, "processor_manufacturer", METRIC_TYPE_GAUGE, "Processor manufacturer information as labels.");
	namespace_metric_family_set(NULL, carg, "processor_max_frequency_hertz", METRIC_TYPE_GAUGE, "Processor maximum frequency in hertz by processor labels.");
	namespace_metric_family_set(NULL, carg, "processor_status", METRIC_TYPE_GAUGE, "Processor status marker by processor labels.");
	namespace_metric_family_set(NULL, carg, "processor_thread_count", METRIC_TYPE_GAUGE, "Processor thread count by processor labels.");
	namespace_metric_family_set(NULL, carg, "processor_version", METRIC_TYPE_GAUGE, "Processor version information as labels.");
	namespace_metric_family_set(NULL, carg, "server_platform", METRIC_TYPE_GAUGE, "Detected server platform marker by platform labels.");
	namespace_metric_family_set(NULL, carg, "service_enabled", METRIC_TYPE_GAUGE, "Systemd service enabled state by service labels.");
	namespace_metric_family_set(NULL, carg, "service_running", METRIC_TYPE_GAUGE, "Systemd service running state by service labels.");
	namespace_metric_family_set(NULL, carg, "service_state", METRIC_TYPE_GAUGE, "Systemd unit ActiveState as int: 0=inactive 1=active 2=activating 3=deactivating 4=failed 5=reloading 6=maintenance (-1=unknown).");
	namespace_metric_family_set(NULL, carg, "service_restarts_total", METRIC_TYPE_COUNTER, "Systemd NRestarts for .service units by service labels.");
	namespace_metric_family_set(NULL, carg, "service_match", METRIC_TYPE_GAUGE, "Systemd service match flag by service labels.");
	namespace_metric_family_set(NULL, carg, "service_tasks_count", METRIC_TYPE_GAUGE, "Systemd service task counters by service and type labels.");
	namespace_metric_family_set(NULL, carg, "timex_offset_seconds", METRIC_TYPE_GAUGE, "Kernel clock offset from adjtimex in seconds.");
	namespace_metric_family_set(NULL, carg, "timex_maxerror_seconds", METRIC_TYPE_GAUGE, "Kernel maximum error estimate from adjtimex in seconds.");
	namespace_metric_family_set(NULL, carg, "timex_sync_status", METRIC_TYPE_GAUGE, "1 when STA_UNSYNC is clear in adjtimex status.");
	namespace_metric_family_set(NULL, carg, "sysctl_data", METRIC_TYPE_GAUGE, "Kernel sysctl value by sysctl name label.");
	namespace_metric_family_set(NULL, carg, "socket_counters", METRIC_TYPE_GAUGE, "Socket counters by protocol/state labels.");
	namespace_metric_family_set(NULL, carg, "socket_match", METRIC_TYPE_GAUGE, "Socket match flag by selector labels.");
	namespace_metric_family_set(NULL, carg, "socket_stat", METRIC_TYPE_GAUGE, "Listening socket presence (value 1) by protocol/address/process labels.");
	namespace_metric_family_set(NULL, carg, "socket_stat_receive_queue_length", METRIC_TYPE_GAUGE, "Socket receive queue current length by socket labels.");
	namespace_metric_family_set(NULL, carg, "socket_stat_receive_queue_limit", METRIC_TYPE_GAUGE, "Socket receive queue limit by socket labels.");

	/* IPMI families. */
	namespace_metric_family_set(NULL, carg, "ipmi_last_power_event", METRIC_TYPE_GAUGE, "IPMI chassis last power event state marker.");
	namespace_metric_family_set(NULL, carg, "ipmi_power_restore_policy", METRIC_TYPE_GAUGE, "IPMI chassis power restore policy marker.");
	namespace_metric_family_set(NULL, carg, "ipmi_dcmi_power_reading_instantaneous", METRIC_TYPE_GAUGE, "IPMI DCMI instantaneous power reading.");
	namespace_metric_family_set(NULL, carg, "ipmi_dcmi_power_reading_minimum", METRIC_TYPE_GAUGE, "IPMI DCMI minimum power reading.");
	namespace_metric_family_set(NULL, carg, "ipmi_dcmi_power_reading_maximum", METRIC_TYPE_GAUGE, "IPMI DCMI maximum power reading.");
	namespace_metric_family_set(NULL, carg, "ipmi_dcmi_power_reading_average_over_sample_period", METRIC_TYPE_GAUGE, "IPMI DCMI average power over sample period.");
	namespace_metric_family_set(NULL, carg, "ipmi_dcmi_power_reading_state", METRIC_TYPE_GAUGE, "IPMI DCMI reading state.");
	namespace_metric_family_set(NULL, carg, "ipmi_lan", METRIC_TYPE_GAUGE, "IPMI LAN status marker.");
	namespace_metric_family_set(NULL, carg, "ipmi_send_command_duration_nanoseconds", METRIC_TYPE_GAUGE, "IPMI command send ioctl duration in nanoseconds.");
	namespace_metric_family_set(NULL, carg, "ipmi_receive_message_duration_nanoseconds", METRIC_TYPE_GAUGE, "IPMI receive message ioctl duration in nanoseconds.");
	namespace_metric_family_set(NULL, carg, "ipmi_system_power", METRIC_TYPE_GAUGE, "IPMI chassis system power state bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_power_overload", METRIC_TYPE_GAUGE, "IPMI chassis power overload status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_power_interlock", METRIC_TYPE_GAUGE, "IPMI chassis power interlock status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_main_power_fault", METRIC_TYPE_GAUGE, "IPMI chassis main power fault status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_power_control_fault", METRIC_TYPE_GAUGE, "IPMI chassis power control fault status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_front_panel_lockout", METRIC_TYPE_GAUGE, "IPMI front panel lockout status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_drive_fault", METRIC_TYPE_GAUGE, "IPMI drive fault status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_chassis_event_ac_failed", METRIC_TYPE_GAUGE, "IPMI chassis event bit: AC failed.");
	namespace_metric_family_set(NULL, carg, "ipmi_chassis_event_fault_main", METRIC_TYPE_GAUGE, "IPMI chassis event bit: main power fault.");
	namespace_metric_family_set(NULL, carg, "ipmi_chassis_event_interlock", METRIC_TYPE_GAUGE, "IPMI chassis event bit: interlock.");
	namespace_metric_family_set(NULL, carg, "ipmi_chassis_event_overload", METRIC_TYPE_GAUGE, "IPMI chassis event bit: overload.");
	namespace_metric_family_set(NULL, carg, "ipmi_chassis_event_power_on_via_ipmi", METRIC_TYPE_GAUGE, "IPMI chassis event bit: power on via IPMI command.");
	namespace_metric_family_set(NULL, carg, "ipmi_chassis_intrusion", METRIC_TYPE_GAUGE, "IPMI chassis intrusion status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_cooling_fan_fault", METRIC_TYPE_GAUGE, "IPMI cooling fan fault status bit.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_status", METRIC_TYPE_GAUGE, "IPMI sensor status by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_stat", METRIC_TYPE_GAUGE, "IPMI sensor numeric value by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_lower_critical", METRIC_TYPE_GAUGE, "IPMI sensor lower critical threshold by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_lower_non_critical", METRIC_TYPE_GAUGE, "IPMI sensor lower non-critical threshold by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_lower_non_recoverable", METRIC_TYPE_GAUGE, "IPMI sensor lower non-recoverable threshold by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_upper_critical", METRIC_TYPE_GAUGE, "IPMI sensor upper critical threshold by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_upper_non_critical", METRIC_TYPE_GAUGE, "IPMI sensor upper non-critical threshold by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_sensor_upper_non_recoverable", METRIC_TYPE_GAUGE, "IPMI sensor upper non-recoverable threshold by sensor labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_eventlog_key", METRIC_TYPE_GAUGE, "IPMI eventlog entry marker by event labels.");
	namespace_metric_family_set(NULL, carg, "ipmi_eventlog_size", METRIC_TYPE_GAUGE, "Number of IPMI eventlog entries.");
}
void ipaddr_info() {
	char addr[512];
	char mask[512];
	char phys[512];
	uv_interface_address_t *info;
	int count, i;
	uint64_t val = 1;

	uv_interface_addresses(&info, &count);
	i = count;

	int64_t count64 = count;
	metric_add_auto("network_interfaces", &count64, DATATYPE_INT, ac->system_carg);
	while (i--) {
		uv_interface_address_t interface = info[i];

		if (system_iface_is_veth(interface.name))
			continue;

		unsigned char phys_addr[6];
		phys_addr[0] = interface.phys_addr[0];
		phys_addr[1] = interface.phys_addr[1];
		phys_addr[2] = interface.phys_addr[2];
		phys_addr[3] = interface.phys_addr[3];
		phys_addr[4] = interface.phys_addr[4];
		phys_addr[5] = interface.phys_addr[5];

		snprintf(phys, sizeof(phys), "%02X:%02X:%02X:%02X:%02X:%02X", phys_addr[0], phys_addr[1], phys_addr[2], phys_addr[3], phys_addr[4], phys_addr[5]);
		//printf("1 %02X:%02X:%02X:%02X:%02X:%02X\n", phys_addr[0], phys_addr[1], phys_addr[2], phys_addr[3], phys_addr[4], phys_addr[5]);
		//printf("2 %u:%u:%u:%u:%u:%u\n", phys_addr[0], phys_addr[1], phys_addr[2], phys_addr[3], phys_addr[4], phys_addr[5]);

		if (interface.address.address4.sin_family == AF_INET) {
			uv_ip4_name(&interface.address.address4, addr, sizeof(addr));
			uv_ip4_name(&interface.netmask.netmask4, mask, sizeof(mask));
			metric_add_labels5("interface_address", &val, DATATYPE_UINT, ac->system_carg, "version", "IPv4", "address", addr, "phys_addr", phys, "iface", interface.name, "mask", mask);
		}
		else if (interface.address.address4.sin_family == AF_INET6) {
			uv_ip6_name(&interface.address.address6, addr, sizeof(addr));
			uv_ip6_name(&interface.netmask.netmask6, mask, sizeof(mask));
			metric_add_labels5("interface_address", &val, DATATYPE_UINT, ac->system_carg, "version", "IPv6", "address", addr, "phys_addr", phys, "iface", interface.name, "mask", mask);
		}
	}

	uv_free_interface_addresses(info, count);

}

void hw_cpu_info()
{
	int count;
	uv_cpu_info_t *cinfo;
	uv_cpu_info(&cinfo, &count);
	uint64_t val = 1;
	int i = count;
	while (i--)
	{
		char socket_num[3];
		char model[256];
		snprintf(socket_num, sizeof(socket_num), "%d", i);
		strlcpy(model, cinfo[i].model ? cinfo[i].model : "", sizeof(model));
		normalize_spaces(model);
		metric_add_labels2("cpu_model", &val, DATATYPE_UINT, ac->system_carg, "model", model, "socket", socket_num);
	}
	uv_free_cpu_info(cinfo, count);
}

void get_utsname()
{
	uv_utsname_t buf;
	uv_os_uname(&buf);
	uint64_t val = 1;
	//printf("sysname: %s, relese: %s, version: %s, machine: %s\n", buf.sysname, buf.release, buf.version, buf.machine);
	metric_add_labels("machine_arch", &val, DATATYPE_UINT, ac->system_carg, "arch", buf.machine);
}

void system_initialize()
{
	extern aconf *ac;
	ac->system_base = 0;
	ac->system_interrupts = 0;
	ac->system_memory = 0;
	ac->system_network = 0;
	ac->system_ethtool = 0;
	ac->system_nfs = 0;
	ac->system_wifi = 0;
	ac->system_wireguard = 0;
	ac->system_zfs = 0;
	ac->system_disk = 0;
	ac->system_process = 0;
	ac->system_cadvisor = 0;
	ac->cadvisor_perf_events = 0;
	ac->system_perf_events = 0;
	perf_functions_config_set(0, 99, 20, 0, NULL, 0);
	ac->system_memory_bandwidth = 0;
	ac->system_services_process = 0;
	ac->system_smart = 0;
	ac->system_nvml = 0;
	ac->system_dcgm = 0;
	ac->system_amdgpu = 0;
	ac->system_macos_gpu = 0;
	ac->system_carg = calloc(1, sizeof(*ac->system_carg));
	ac->system_carg->ttl = 600;
	ac->system_carg->curr_ttl = 0;
	ac->system_ttl_set = 0;
	ac->scs = calloc(1, sizeof(system_cpu_stats));
	ac->system_sysfs = strdup("/sys/");
	ac->system_procfs = strdup("/proc/");
	ac->system_rundir = strdup("/run/");
	ac->system_usrdir = strdup("/usr/");
	ac->system_etcdir = strdup("/etc/");
	ac->system_pidfile = calloc(1, sizeof(*ac->system_pidfile));

	ac->process_match = calloc(1, sizeof(match_rules));
	ac->process_match->hash = alligator_ht_init(NULL);

	ac->packages_match = calloc(1, sizeof(match_rules));
	ac->packages_match->hash = alligator_ht_init(NULL);

	ac->services_match = calloc(1, sizeof(match_rules));
	ac->services_match->hash = alligator_ht_init(NULL);

	ac->services_process_match = calloc(1, sizeof(match_rules));
	ac->services_process_match->hash = alligator_ht_init(NULL);

	ac->system_userprocess = alligator_ht_init(NULL);
	ac->system_groupprocess = alligator_ht_init(NULL);
	ac->system_services_checking_users = alligator_ht_init(NULL);

	ac->system_sysctl = alligator_ht_init(NULL);
	system_register_metric_families(ac->system_carg);
}


int is_container(int8_t platform) {
	return (!platform) || (platform > 4) ? 0 : 1;
}