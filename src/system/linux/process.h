#pragma once
#ifdef __linux__
#include <stdint.h>

/* When runnable_out is non-NULL, stores running+uninterruptible task count (for LXC load). */
void find_pid(int8_t lightweight, uint64_t *runnable_out);
void get_pidfile_stats();
void get_userprocess_stats();
void cgroup_procs_scrape(char *cgroup_path);
void clear_counts_process();
void fill_counts_process();
long linux_user_hz(void);
/* Field 22 of /proc/<pid>/stat: starttime in clock ticks since host boot. */
int proc_pid_starttime_ticks(const char *path, uint64_t *out);
int userprocess_compare(const void *arg, const void *obj);
int system_string_compare(const void *arg, const void *obj);
#endif
