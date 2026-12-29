#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdio.h>
#include <libgen.h>
#include <limits.h>
#include <fcntl.h>
#include <stdint.h>
#include "system/common.h"
#include "config/plain.h"
#include "system/linux/perf_functions.h"
#include "system/linux/nvml.h"
#include "system/linux/dcgm.h"
#include "system/linux/amdgpu.h"
#include "system/macosx/gpu.h"
#include "api/api.h"
#ifdef __linux__
#include <sys/socket.h>
#include <sys/stat.h>
#include <linux/rtnetlink.h>
#include <linux/pkt_sched.h>
#include <linux/dcbnl.h>
#include "system/linux/qdisc.h"
#include "system/linux/dcb.h"
#include "system/linux/host_misc.h"
#include "system/linux/process.h"
#include "system/linux/wifi.h"
#include <linux/genetlink.h>
#include <linux/netlink.h>
#endif
#include "system/linux/disk.h"
extern aconf *ac;
void get_system_metrics();
void system_fast_scrape();
void system_slow_scrape();
#ifdef __linux__
void get_uptime(void);
void get_device_tree_info(void);
void get_distribution_name();
#endif

#ifdef __linux__
#ifndef TCA_STATS2
#define TCA_STATS2 7
#endif
#ifndef TCA_STATS_BASIC
#define TCA_STATS_BASIC 1
#endif
#ifndef TCA_STATS_QUEUE
#define TCA_STATS_QUEUE 3
#endif
#ifndef DCB_ATTR_IEEE
#define DCB_ATTR_IEEE 13
#endif
#ifndef DCB_ATTR_IEEE_PFC
#define DCB_ATTR_IEEE_PFC 2
#endif
#ifndef DCB_CMD_IEEE_GET
#define DCB_CMD_IEEE_GET 21
#endif
#ifndef IEEE_8021QAZ_MAX_TCS
#define IEEE_8021QAZ_MAX_TCS 8
#endif

static size_t ut_put_rta(char *buf, size_t off, size_t cap, uint16_t type, const void *data, size_t dlen)
{
	size_t alen = RTA_LENGTH(dlen);
	struct rtattr *rta;
	if (off + RTA_ALIGN(alen) > cap)
		return off;
	rta = (struct rtattr *)(buf + off);
	rta->rta_type = type;
	rta->rta_len = (unsigned short)alen;
	if (dlen && data)
		memcpy(RTA_DATA(rta), data, dlen);
	return off + RTA_ALIGN(alen);
}

void test_qdisc_parse_attrs_emit(void)
{
	char attrs[256];
	char nested[64];
	size_t noff = 0;
	size_t off = 0;
	uint64_t bytes = 12345;
	uint32_t packets = 67;
	uint32_t qlen = 3, backlog = 1500, drops = 9, requeues = 2, overlimits = 1;
	unsigned char basic[12];
	unsigned char queue[20];

	memcpy(basic, &bytes, 8);
	memcpy(basic + 8, &packets, 4);
	memcpy(queue + 0, &qlen, 4);
	memcpy(queue + 4, &backlog, 4);
	memcpy(queue + 8, &drops, 4);
	memcpy(queue + 12, &requeues, 4);
	memcpy(queue + 16, &overlimits, 4);

	noff = ut_put_rta(nested, noff, sizeof(nested), TCA_STATS_BASIC, basic, sizeof(basic));
	noff = ut_put_rta(nested, noff, sizeof(nested), TCA_STATS_QUEUE, queue, sizeof(queue));

	off = ut_put_rta(attrs, off, sizeof(attrs), TCA_KIND, "fq_codel", strlen("fq_codel") + 1);
	off = ut_put_rta(attrs, off, sizeof(attrs), TCA_STATS2, nested, noff);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		qdisc_parse_attrs_emit("eth0", TC_H_ROOT, attrs, off));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		qdisc_parse_attrs_emit("eth0", 0, attrs, off));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		qdisc_parse_attrs_emit("veth0", TC_H_ROOT, attrs, off));

	metric_test_run(CMP_EQUAL, "qdisc_bytes_total{device=\"eth0\",kind=\"fq_codel\"}", "qdisc_bytes_total", 12345);
	metric_test_run(CMP_EQUAL, "qdisc_packets_total{device=\"eth0\",kind=\"fq_codel\"}", "qdisc_packets_total", 67);
	metric_test_run(CMP_EQUAL, "qdisc_drops_total{device=\"eth0\",kind=\"fq_codel\"}", "qdisc_drops_total", 9);
	metric_test_run(CMP_EQUAL, "qdisc_requeues_total{device=\"eth0\",kind=\"fq_codel\"}", "qdisc_requeues_total", 2);
	metric_test_run(CMP_EQUAL, "qdisc_overlimits_total{device=\"eth0\",kind=\"fq_codel\"}", "qdisc_overlimits_total", 1);
	metric_test_run(CMP_EQUAL, "qdisc_queue_length{device=\"eth0\",kind=\"fq_codel\"}", "qdisc_queue_length", 3);
	metric_test_run(CMP_EQUAL, "qdisc_backlog_bytes{device=\"eth0\",kind=\"fq_codel\"}", "qdisc_backlog_bytes", 1500);
}

void test_dcb_parse_ieee_emit(void)
{
	char buf[512];
	char ieee_nested[256];
	size_t ioff = 0;
	size_t off = 0;
	struct dcbmsg dcb;
	struct ieee_pfc pfc;
	int i;

	memset(&dcb, 0, sizeof(dcb));
	dcb.dcb_family = AF_UNSPEC;
	dcb.cmd = DCB_CMD_IEEE_GET;
	memset(&pfc, 0, sizeof(pfc));
	pfc.pfc_cap = 8;
	pfc.pfc_en = 0xff;
	for (i = 0; i < IEEE_8021QAZ_MAX_TCS; ++i) {
		pfc.requests[i] = (uint64_t)(100 + i);
		pfc.indications[i] = (uint64_t)(200 + i);
	}

	ioff = ut_put_rta(ieee_nested, ioff, sizeof(ieee_nested), DCB_ATTR_IEEE_PFC, &pfc, sizeof(pfc));

	memset(buf, 0, sizeof(buf));
	memcpy(buf, &dcb, sizeof(dcb));
	off = NLMSG_ALIGN(sizeof(dcb));
	off = ut_put_rta(buf, off, sizeof(buf), DCB_ATTR_IEEE, ieee_nested, ioff);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dcb_parse_ieee_emit("eth0", buf, off));
	metric_test_run(CMP_EQUAL, "dcb_pfc_sent_total{device=\"eth0\",prio=\"0\"}", "dcb_pfc_sent_total", 100);
	metric_test_run(CMP_EQUAL, "dcb_pfc_sent_total{device=\"eth0\",prio=\"7\"}", "dcb_pfc_sent_total", 107);
	metric_test_run(CMP_EQUAL, "dcb_pfc_received_total{device=\"eth0\",prio=\"0\"}", "dcb_pfc_received_total", 200);
	metric_test_run(CMP_EQUAL, "dcb_pfc_received_total{device=\"eth0\",prio=\"3\"}", "dcb_pfc_received_total", 203);
}
#endif

void test_system_iface_is_veth(void) {
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, system_iface_is_veth("veth9cb223a"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, system_iface_is_veth("veth"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, system_iface_is_veth("vethernet"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, system_iface_is_veth("eth0"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, system_iface_is_veth("docker0"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, system_iface_is_veth("br-abc123"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, system_iface_is_veth(""));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, system_iface_is_veth(NULL));
}

void test_nvml_emit_metrics(void)
{
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

	nvml_emit_globals(carg, 2, "570.86");
	metric_test_run(CMP_EQUAL, "nvml_gpu_count", "nvml_gpu_count", 2);
	metric_test_run(CMP_EQUAL, "nvml_driver_version{version=\"570.86\"}", "nvml_driver_version", 1);

	nvml_device_snapshot snap;
	memset(&snap, 0, sizeof(snap));
	strlcpy(snap.name, "Tesla_T4", sizeof(snap.name));
	strlcpy(snap.uuid, "GPU-test-uuid", sizeof(snap.uuid));
	strlcpy(snap.serial, "0324218021234", sizeof(snap.serial));
	strlcpy(snap.index, "0", sizeof(snap.index));
	strlcpy(snap.pci_bus_id, "00000000:3B:00.0", sizeof(snap.pci_bus_id));
	strlcpy(snap.brand, "Tesla", sizeof(snap.brand));
	strlcpy(snap.pstate, "P0", sizeof(snap.pstate));
	snap.have = NVML_HAVE_DEVICE_INFO | NVML_HAVE_UTIL_GPU | NVML_HAVE_UTIL_MEM |
		NVML_HAVE_MEMORY | NVML_HAVE_TEMP_GPU | NVML_HAVE_POWER_USAGE |
		NVML_HAVE_CLOCK_SM | NVML_HAVE_PSTATE | NVML_HAVE_THROTTLE;
	snap.util_gpu_percent = 42;
	snap.util_memory_percent = 17;
	snap.memory_free_bytes = 1024.0 * 1024.0 * 1024.0;
	snap.memory_used_bytes = 512.0 * 1024.0 * 1024.0;
	snap.memory_total_bytes = 1536.0 * 1024.0 * 1024.0;
	snap.temperature_gpu_celsius = 55;
	snap.power_usage_watt = 70.5;
	snap.clocks_sm_mhz = 1590;
	snap.clocks_throttle_reasons = 0x1; /* GPU idle */

	nvml_emit_device(carg, &snap);

	metric_test_run(CMP_EQUAL,
		"nvml_utilization_gpu_percent{name=\"Tesla_T4\",uuid=\"GPU-test-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"nvml_utilization_gpu_percent", 42);
	metric_test_run(CMP_EQUAL,
		"nvml_memory_used_bytes{name=\"Tesla_T4\",uuid=\"GPU-test-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"nvml_memory_used_bytes", 512.0 * 1024.0 * 1024.0);
	metric_test_run(CMP_EQUAL,
		"nvml_temperature_gpu_celsius{name=\"Tesla_T4\",uuid=\"GPU-test-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"nvml_temperature_gpu_celsius", 55);
	metric_test_run(CMP_EQUAL,
		"nvml_power_usage_watt{name=\"Tesla_T4\",uuid=\"GPU-test-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"nvml_power_usage_watt", 70.5);
	metric_test_run(CMP_EQUAL,
		"nvml_pstate{name=\"Tesla_T4\",uuid=\"GPU-test-uuid\",serial=\"0324218021234\",index=\"0\",pstate=\"P0\"}",
		"nvml_pstate", 1);
	metric_test_run(CMP_EQUAL,
		"nvml_clocks_throttle_gpu_idle{name=\"Tesla_T4\",uuid=\"GPU-test-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"nvml_clocks_throttle_gpu_idle", 1);

	free(carg);
}

void test_nvml_config_enable(void)
{
	int saved = ac->system_nvml;
	ac->system_nvml = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"nvml\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_nvml);
	ac->system_nvml = saved;
}

void test_dcgm_emit_metrics(void)
{
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

	dcgm_emit_globals(carg, 2, 1);
	metric_test_run(CMP_EQUAL, "dcgm_gpu_count", "dcgm_gpu_count", 2);
	metric_test_run(CMP_EQUAL, "dcgm_profiling_available", "dcgm_profiling_available", 1);

	dcgm_device_snapshot snap;
	memset(&snap, 0, sizeof(snap));
	strlcpy(snap.name, "Tesla_T4", sizeof(snap.name));
	strlcpy(snap.uuid, "GPU-dcgm-uuid", sizeof(snap.uuid));
	strlcpy(snap.serial, "0324218021234", sizeof(snap.serial));
	strlcpy(snap.index, "0", sizeof(snap.index));
	strlcpy(snap.pci_bus_id, "00000000:3B:00.0", sizeof(snap.pci_bus_id));
	snap.have = DCGM_HAVE_DEVICE_INFO | DCGM_HAVE_SM_ACTIVE | DCGM_HAVE_SM_OCCUPANCY |
		DCGM_HAVE_TENSOR | DCGM_HAVE_DRAM | DCGM_HAVE_GR_ENGINE;
	snap.gr_engine_active_ratio = 0.25;
	snap.sm_active_ratio = 0.42;
	snap.sm_occupancy_ratio = 0.33;
	snap.tensor_active_ratio = 0.11;
	snap.dram_active_ratio = 0.55;

	dcgm_emit_device(carg, &snap);

	metric_test_run(CMP_EQUAL,
		"dcgm_sm_active_ratio{name=\"Tesla_T4\",uuid=\"GPU-dcgm-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"dcgm_sm_active_ratio", 0.42);
	metric_test_run(CMP_EQUAL,
		"dcgm_dram_active_ratio{name=\"Tesla_T4\",uuid=\"GPU-dcgm-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"dcgm_dram_active_ratio", 0.55);
	metric_test_run(CMP_EQUAL,
		"dcgm_tensor_active_ratio{name=\"Tesla_T4\",uuid=\"GPU-dcgm-uuid\",serial=\"0324218021234\",index=\"0\"}",
		"dcgm_tensor_active_ratio", 0.11);
	metric_test_run(CMP_EQUAL,
		"dcgm_device_info{name=\"Tesla_T4\",uuid=\"GPU-dcgm-uuid\",serial=\"0324218021234\",index=\"0\",pci_bus_id=\"00000000:3B:00.0\"}",
		"dcgm_device_info", 1);

	free(carg);
}

void test_dcgm_config_enable(void)
{
	int saved = ac->system_dcgm;
	ac->system_dcgm = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"dcgm\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_dcgm);
	ac->system_dcgm = saved;
}

void test_amdgpu_emit_metrics(void)
{
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

	amdgpu_emit_globals(carg, 1);
	metric_test_run(CMP_EQUAL, "amdgpu_gpu_count", "amdgpu_gpu_count", 1);

	amdgpu_device_snapshot snap;
	memset(&snap, 0, sizeof(snap));
	strlcpy(snap.name, "Navi_21", sizeof(snap.name));
	strlcpy(snap.index, "0", sizeof(snap.index));
	strlcpy(snap.pci, "0000:3B:00.0", sizeof(snap.pci));
	strlcpy(snap.unique_id, "gpu-test-uid", sizeof(snap.unique_id));
	strlcpy(snap.vbios, "113-TEST", sizeof(snap.vbios));
	snap.have = AMDGPU_HAVE_DEVICE_INFO | AMDGPU_HAVE_UTIL_GPU | AMDGPU_HAVE_UTIL_MEM |
		AMDGPU_HAVE_VRAM | AMDGPU_HAVE_CLOCK_SCLK | AMDGPU_HAVE_POWER_AVG | AMDGPU_HAVE_FAN;
	snap.util_gpu_percent = 37;
	snap.util_memory_percent = 12;
	snap.vram_total_bytes = 17179869184.0;
	snap.vram_used_bytes = 2147483648.0;
	snap.vram_free_bytes = 15032385536.0;
	snap.clocks_sclk_mhz = 1801;
	snap.power_average_watt = 85;
	snap.fan_speed_rpm = 1200;
	snap.n_temps = 1;
	strlcpy(snap.temps[0].sensor, "edge", sizeof(snap.temps[0].sensor));
	snap.temps[0].celsius = 45;

	amdgpu_emit_device(carg, &snap);

	metric_test_run(CMP_EQUAL,
		"amdgpu_utilization_gpu_percent{name=\"Navi_21\",index=\"0\",pci=\"0000:3B:00.0\",unique_id=\"gpu-test-uid\"}",
		"amdgpu_utilization_gpu_percent", 37);
	metric_test_run(CMP_EQUAL,
		"amdgpu_memory_vram_used_bytes{name=\"Navi_21\",index=\"0\",pci=\"0000:3B:00.0\",unique_id=\"gpu-test-uid\"}",
		"amdgpu_memory_vram_used_bytes", 2147483648.0);
	metric_test_run(CMP_EQUAL,
		"amdgpu_power_average_watt{name=\"Navi_21\",index=\"0\",pci=\"0000:3B:00.0\",unique_id=\"gpu-test-uid\"}",
		"amdgpu_power_average_watt", 85);
	metric_test_run(CMP_EQUAL,
		"amdgpu_temperature_celsius{name=\"Navi_21\",index=\"0\",pci=\"0000:3B:00.0\",unique_id=\"gpu-test-uid\",sensor=\"edge\"}",
		"amdgpu_temperature_celsius", 45);
	metric_test_run(CMP_EQUAL,
		"amdgpu_device_info{name=\"Navi_21\",index=\"0\",pci=\"0000:3B:00.0\",unique_id=\"gpu-test-uid\",vbios=\"113-TEST\"}",
		"amdgpu_device_info", 1);

	free(carg);
}

void test_amdgpu_config_enable(void)
{
	int saved = ac->system_amdgpu;
	ac->system_amdgpu = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"amdgpu\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_amdgpu);
	ac->system_amdgpu = saved;
}

void test_macos_gpu_emit_metrics(void)
{
	context_arg *carg = calloc(1, sizeof(*carg));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

	macos_gpu_emit_globals(carg, 1);
	metric_test_run(CMP_EQUAL, "macos_gpu_gpu_count", "macos_gpu_gpu_count", 1);

	macos_gpu_device_snapshot snap;
	memset(&snap, 0, sizeof(snap));
	strlcpy(snap.name, "Apple M4 Pro", sizeof(snap.name));
	strlcpy(snap.class_name, "AGXAcceleratorG16X", sizeof(snap.class_name));
	strlcpy(snap.index, "0", sizeof(snap.index));
	strlcpy(snap.compat, "gpu,t6040", sizeof(snap.compat));
	snap.have = MACOS_GPU_HAVE_DEVICE_INFO | MACOS_GPU_HAVE_UTIL_DEVICE |
		MACOS_GPU_HAVE_UTIL_RENDERER | MACOS_GPU_HAVE_UTIL_TILER |
		MACOS_GPU_HAVE_MEM_ALLOC | MACOS_GPU_HAVE_MEM_IN_USE |
		MACOS_GPU_HAVE_CORE_COUNT | MACOS_GPU_HAVE_RECOVERY;
	snap.util_device_percent = 10;
	snap.util_renderer_percent = 10;
	snap.util_tiler_percent = 9;
	snap.memory_alloc_bytes = 7517798400.0;
	snap.memory_in_use_bytes = 1382596608.0;
	snap.core_count = 20;
	snap.recovery_count = 0;

	macos_gpu_emit_device(carg, &snap);

	metric_test_run(CMP_EQUAL,
		"macos_gpu_utilization_device_percent{name=\"Apple M4 Pro\",class=\"AGXAcceleratorG16X\",index=\"0\"}",
		"macos_gpu_utilization_device_percent", 10);
	metric_test_run(CMP_EQUAL,
		"macos_gpu_memory_in_use_bytes{name=\"Apple M4 Pro\",class=\"AGXAcceleratorG16X\",index=\"0\"}",
		"macos_gpu_memory_in_use_bytes", 1382596608.0);
	metric_test_run(CMP_EQUAL,
		"macos_gpu_core_count{name=\"Apple M4 Pro\",class=\"AGXAcceleratorG16X\",index=\"0\"}",
		"macos_gpu_core_count", 20);
	metric_test_run(CMP_EQUAL,
		"macos_gpu_device_info{name=\"Apple M4 Pro\",class=\"AGXAcceleratorG16X\",index=\"0\",compat=\"gpu,t6040\"}",
		"macos_gpu_device_info", 1);

	free(carg);
}

void test_macos_gpu_config_enable(void)
{
	int saved = ac->system_macos_gpu;
	ac->system_macos_gpu = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"macos_gpu\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_macos_gpu);
	ac->system_macos_gpu = saved;
}

void test_nfs_config_enable(void)
{
	int saved = ac->system_nfs;
	ac->system_nfs = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"nfs\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_nfs);
	ac->system_nfs = saved;
}

void test_wifi_config_enable(void)
{
	int saved = ac->system_wifi;
	ac->system_wifi = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"wifi\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_wifi);
	ac->system_wifi = saved;
}

void test_wireguard_config_enable(void)
{
	int saved = ac->system_wireguard;
	ac->system_wireguard = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"wireguard\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_wireguard);
	ac->system_wireguard = saved;
}

void test_zfs_config_enable(void)
{
	int saved = ac->system_zfs;
	ac->system_zfs = 0;
	http_api_v1(NULL, NULL, "{ \"system\": { \"zfs\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_zfs);
	ac->system_zfs = saved;
}

void test_perf_functions_config_and_pure(void)
{
	uint64_t attempts[3];
	size_t natt;
	uint64_t addr = 0;
	char name[64];
	perf_kallsym syms[3];
	perf_fn_count items[5];
	size_t idx[3];
	size_t nsel;
	int64_t below = 0;
	int saved_base = ac->system_base;
	string *s;
	char *json_s;
	const char *plain =
		"system {\n"
		"    perf_functions [nf_hook_slow] [tcp_v4_rcv] sys_percent=40 freq=49 top=3;\n"
		"}\n";

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ac->system_perf_functions);

	http_api_v1(NULL, NULL, "{ \"system\": { \"perf_functions\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_perf_functions);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 99, (int)ac->system_perf_functions_freq);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 20, (int)ac->system_perf_functions_top);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)ac->system_perf_functions_sys_percent);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)ac->system_perf_functions_allow_n);

	http_api_v1(NULL, NULL, "{ \"system\": { \"perf_functions\": { \"freq\": 50, \"top\": 7, \"sys_percent\": 40, \"functions\": [\"nf_hook_slow\", \"tcp_v4_rcv\"] } } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 50, (int)ac->system_perf_functions_freq);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, (int)ac->system_perf_functions_top);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 40, (int)ac->system_perf_functions_sys_percent);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)ac->system_perf_functions_allow_n);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nf_hook_slow", ac->system_perf_functions_allow[0]);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp_v4_rcv", ac->system_perf_functions_allow[1]);

	s = string_init(256);
	string_cat(s, (char *)plain, strlen(plain));
	json_s = config_plain_to_json(s);
	string_free(s);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
	http_api_v1(NULL, NULL, json_s);
	free(json_s);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, ac->system_perf_functions);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 49, (int)ac->system_perf_functions_freq);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)ac->system_perf_functions_top);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 40, (int)ac->system_perf_functions_sys_percent);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)ac->system_perf_functions_allow_n);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nf_hook_slow", ac->system_perf_functions_allow[0]);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp_v4_rcv", ac->system_perf_functions_allow[1]);

	perf_functions_config_set(0, 99, 20, 0, NULL, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ac->system_perf_functions);
	http_api_v1(NULL, NULL, "{ \"system\": { \"base\": {} } }");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ac->system_perf_functions);
	ac->system_base = saved_base;

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_kallsyms_parse_line("ffffffff81001230 T tcp_v4_rcv\n", &addr, name, sizeof(name)));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp_v4_rcv", name);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_kallsyms_parse_line("ffffffffa0123456 t nf_hook_slow\t[nf_conntrack]\n", &addr, name, sizeof(name)));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nf_hook_slow", name);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_kallsyms_parse_line("ffffffff8100abcd W weak_fn\n", &addr, name, sizeof(name)));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "weak_fn", name);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_kallsyms_parse_line("0000000000000000 t hidden\n", &addr, name, sizeof(name)));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_kallsyms_parse_line("ffffffff81000000 D not_text\n", &addr, name, sizeof(name)));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_kallsyms_parse_line("not a line\n", &addr, name, sizeof(name)));

	syms[0].addr = 0x1000;
	syms[0].name = (char *)"tcp_v4_rcv";
	syms[1].addr = 0x2000;
	syms[1].name = (char *)"nf_hook_slow";
	syms[2].addr = 0x5000;
	syms[2].name = (char *)"spin";
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp_v4_rcv", perf_kallsyms_resolve(syms, 3, 0x1000));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp_v4_rcv", perf_kallsyms_resolve(syms, 3, 0x1800));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nf_hook_slow", perf_kallsyms_resolve(syms, 3, 0x2000));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nf_hook_slow", perf_kallsyms_resolve(syms, 3, 0x4fff));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "spin", perf_kallsyms_resolve(syms, 3, 0x5000));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "spin", perf_kallsyms_resolve(syms, 3, 0x5000 + 1024));
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, perf_kallsyms_resolve(syms, 3, 0x500));
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, perf_kallsyms_resolve(syms, 3, 0x5000 + (1024 * 1024) + 1));

	{
		perf_kallsym *tab = NULL;
		char *blob = NULL;
		size_t ntab = 0, blen = 0;
		size_t base, one, two;
		const char *text1 =
			"ffffffff81000000 T alpha_fn\n"
			"ffffffff81001000 t beta_fn\t[mod]\n"
			"ffffffff81000000 D not_text\n";
		const char *text2 = "ffffffff81002000 T gamma_fn\n";

		base = perf_kallsyms_bytes_live();
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_kallsyms_table_set(&tab, &ntab, &blob, &blen, text1));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)ntab);
		assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "alpha_fn", perf_kallsyms_resolve(tab, ntab, 0xffffffff81000000ULL));
		assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "beta_fn", perf_kallsyms_resolve(tab, ntab, 0xffffffff81001000ULL));
		one = perf_kallsyms_bytes_live();
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, one > base);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_kallsyms_table_set(&tab, &ntab, &blob, &blen, text2));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)ntab);
		assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "gamma_fn", perf_kallsyms_resolve(tab, ntab, 0xffffffff81002000ULL));
		assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, perf_kallsyms_resolve(tab, ntab, 0xffffffff81000000ULL));
		two = perf_kallsyms_bytes_live();
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, two < one);
		perf_kallsyms_table_free(tab, ntab, blob, blen);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)base, (int)perf_kallsyms_bytes_live());
	}

	items[0].name = "spin";
	items[0].count = 3;
	items[1].name = "tcp";
	items[1].count = 8;
	items[2].name = "nf";
	items[2].count = 8;
	items[3].name = "idle";
	items[3].count = 0;
	items[4].name = "copy";
	items[4].count = 1;
	nsel = perf_functions_select_top(items, 5, 2, idx);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)nsel);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "nf", items[idx[0]].name);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "tcp", items[idx[1]].name);
	nsel = perf_functions_select_top(items, 5, 3, idx);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)nsel);
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "spin", items[idx[2]].name);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_gate_decide(0, 0, 0, 0, &below, 1000, 60));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)below);
	below = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_gate_decide(40, 1, 40, 0, &below, 1000, 60));
	below = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_functions_gate_decide(39, 1, 40, 0, &below, 1000, 60));
	below = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_functions_gate_decide(0, 0, 40, 0, &below, 1000, 60));
	below = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_gate_decide(10, 1, 40, 1, &below, 1000, 60));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)below);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_gate_decide(10, 1, 40, 1, &below, 1059, 60));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)below);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_functions_gate_decide(10, 1, 40, 1, &below, 1060, 60));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)below);
	below = 50;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_gate_decide(80, 1, 40, 1, &below, 2000, 60));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)below);

	natt = perf_functions_freq_attempts(99, attempts, 3);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, (int)natt);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 99, (int)attempts[0]);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 49, (int)attempts[1]);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)attempts[2]);
	natt = perf_functions_freq_attempts(49, attempts, 3);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)natt);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 49, (int)attempts[0]);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)attempts[1]);
	natt = perf_functions_freq_attempts(1, attempts, 3);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)natt);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)attempts[0]);
	natt = perf_functions_freq_attempts(0, attempts, 3);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 99, (int)attempts[0]);

	{
		unsigned char buf[64];
		unsigned char ring[32];
		unsigned char rec[16];
		perf_fn_ring_step step;
		uint32_t type;
		uint16_t misc, size;
		uint64_t ip, id, lost;
		uint64_t pages = 0;
		uint64_t eff;
		uint64_t cap_slots;
		const char *plain_half =
			"system {\n"
			"    perf_functions sys_percent=0.5;\n"
			"}\n";
		double sp;
		size_t bi;

		memset(buf, 0, sizeof(buf));
		type = PERF_FN_RECORD_SAMPLE;
		misc = PERF_FN_MISC_KERNEL;
		size = 16;
		ip = 0xabc;
		memcpy(buf + 0, &type, 4);
		memcpy(buf + 4, &misc, 2);
		memcpy(buf + 6, &size, 2);
		memcpy(buf + 8, &ip, 8);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 16, 0, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 16, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, (int)step.dropped);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, step.skip_window);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.take_ip);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0xabc, (int)step.ip);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_functions_ring_step(buf, 4096, 16, step.tail, &step));

		memset(buf, 0, sizeof(buf));
		type = PERF_FN_RECORD_LOST;
		misc = 0;
		size = 24;
		id = 3;
		lost = 11;
		memcpy(buf + 0, &type, 4);
		memcpy(buf + 4, &misc, 2);
		memcpy(buf + 6, &size, 2);
		memcpy(buf + 8, &id, 8);
		memcpy(buf + 16, &lost, 8);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 24, 0, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 24, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 11, (int)step.dropped);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, step.take_ip);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, step.skip_window);

		memset(buf, 0, sizeof(buf));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 64, 0, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 64, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.skip_window);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4, (int)step.dropped);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_functions_ring_step(buf, 4096, 64, step.tail, &step));

		memset(buf, 0, sizeof(buf));
		type = PERF_FN_RECORD_SAMPLE;
		misc = PERF_FN_MISC_KERNEL;
		size = 32;
		memcpy(buf + 0, &type, 4);
		memcpy(buf + 4, &misc, 2);
		memcpy(buf + 6, &size, 2);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 20, 0, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 20, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.skip_window);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)step.dropped);

		memset(buf, 0, sizeof(buf));
		type = PERF_FN_RECORD_SAMPLE;
		size = 5000;
		memcpy(buf + 0, &type, 4);
		memcpy(buf + 6, &size, 2);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 100, 0, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 100, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.skip_window);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 6, (int)step.dropped);

		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 4096 + 160, 0, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 4096 + 160, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.skip_window);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (4096 + 160) / 16, (int)step.dropped);

		memset(buf, 0, sizeof(buf));
		type = PERF_FN_RECORD_SAMPLE;
		misc = PERF_FN_MISC_KERNEL;
		size = 16;
		ip = 0x1000;
		memcpy(buf + 0, &type, 4);
		memcpy(buf + 4, &misc, 2);
		memcpy(buf + 6, &size, 2);
		memcpy(buf + 8, &ip, 8);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 64, 0, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 16, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.take_ip);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(buf, 4096, 64, step.tail, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 64, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.skip_window);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_functions_ring_step(buf, 4096, 64, step.tail, &step));

		memset(ring, 0, sizeof(ring));
		memset(rec, 0, sizeof(rec));
		type = PERF_FN_RECORD_SAMPLE;
		misc = PERF_FN_MISC_KERNEL;
		size = 16;
		ip = 0x55aa;
		memcpy(rec + 0, &type, 4);
		memcpy(rec + 4, &misc, 2);
		memcpy(rec + 6, &size, 2);
		memcpy(rec + 8, &ip, 8);
		for (bi = 0; bi < sizeof(rec); bi++)
			ring[(28 + bi) % 32] = rec[bi];
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, perf_functions_ring_step(ring, 32, 44, 28, &step));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 44, (int)step.tail);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, step.take_ip);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x55aa, (int)step.ip);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, step.skip_window);

		eff = perf_functions_ring_fit(99, 10000, 4096, &pages);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 99, (int)eff);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 8, (int)pages);
		eff = perf_functions_ring_fit(100000, 10000, 4096, &pages);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3276, (int)eff);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)PERF_FUNCTIONS_RING_PAGES_MAX, (int)pages);
		cap_slots = (PERF_FUNCTIONS_RING_PAGES_MAX * 4096) / PERF_FUNCTIONS_SAMPLE_REC;
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, (int)((eff * 10000) / 1000 <= cap_slots));

		s = string_init(256);
		string_cat(s, (char *)plain_half, strlen(plain_half));
		json_s = config_plain_to_json(s);
		string_free(s);
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, json_s);
		http_api_v1(NULL, NULL, json_s);
		free(json_s);
		sp = ac->system_perf_functions_sys_percent;
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, sp > 0.49 && sp < 0.51);
		below = 0;
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, perf_functions_gate_decide(0, 1, sp, 0, &below, 1000, 60));
	}

	perf_functions_config_set(0, 99, 20, 0, NULL, 0);
}

/*
 * Build a minimal SMBIOS Type 4 (Processor Information) record with strings.
 * formatted_len 0x30 includes Core/Thread Count 2; 0x26 is pre-3.0 (no *_2).
 * layout: header+body (formatted_len) + strings + double NUL.
 */
static size_t ut_smbios_type4(uint8_t *buf, size_t cap, uint16_t handle,
	uint8_t formatted_len,
	uint8_t socket_idx, uint8_t manufacturer_idx, uint8_t version_idx,
	uint8_t core_count, uint8_t core_enabled, uint8_t thread_count,
	uint16_t core_count_2, uint16_t core_enabled_2, uint16_t thread_count_2,
	const char *s1, const char *s2, const char *s3)
{
	size_t off = 0;
	size_t i;
	const char *strings[3];
	size_t nstr = 0;

	if (formatted_len < 0x26 || cap < (size_t)formatted_len + 8)
		return 0;
	memset(buf, 0, formatted_len);
	buf[0] = 4;
	buf[1] = formatted_len;
	buf[2] = (uint8_t)(handle & 0xff);
	buf[3] = (uint8_t)((handle >> 8) & 0xff);
	buf[4] = socket_idx;
	buf[5] = 3; /* Central Processor */
	buf[7] = manufacturer_idx;
	buf[16] = version_idx;
	buf[24] = 0x41; /* socket populated + enabled */
	buf[35] = core_count;
	buf[36] = core_enabled;
	buf[37] = thread_count;
	if (formatted_len >= 0x30) {
		buf[42] = (uint8_t)(core_count_2 & 0xff);
		buf[43] = (uint8_t)((core_count_2 >> 8) & 0xff);
		buf[44] = (uint8_t)(core_enabled_2 & 0xff);
		buf[45] = (uint8_t)((core_enabled_2 >> 8) & 0xff);
		buf[46] = (uint8_t)(thread_count_2 & 0xff);
		buf[47] = (uint8_t)((thread_count_2 >> 8) & 0xff);
	}
	off = formatted_len;

	if (s1)
		strings[nstr++] = s1;
	if (s2)
		strings[nstr++] = s2;
	if (s3)
		strings[nstr++] = s3;
	for (i = 0; i < nstr; i++) {
		size_t len = strlen(strings[i]) + 1;
		if (off + len + 1 > cap)
			return 0;
		memcpy(buf + off, strings[i], len);
		off += len;
	}
	if (off + 1 > cap)
		return 0;
	buf[off++] = 0; /* end of strings */
	return off;
}

/* Return 1 if PromQL query yields at least one sample for metric_name. */
static int ut_metric_exists(const char *query, const char *metric_name)
{
	metric_query_context *mqc = promql_parser(NULL, (char *)query, strlen(query));
	string *body;
	json_error_t error;
	json_t *root;
	uint64_t obj_size;
	uint64_t i;
	int found = 0;

	if (!mqc)
		return 0;
	body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, 0, NULL, NULL, NULL, NULL, NULL);
	if (!body)
		return 0;
	root = json_loads(body->s, 0, &error);
	string_free(body);
	if (!root)
		return 0;
	obj_size = json_array_size(root);
	for (i = 0; i < obj_size && !found; i++) {
		json_t *metric = json_array_get(root, i);
		json_t *labels;
		const char *sname;
		json_t *value;
		if (!metric)
			continue;
		labels = json_object_get(metric, "labels");
		if (!labels)
			continue;
		json_object_foreach(labels, sname, value) {
			const char *svalue = json_string_value(value);
			if (sname && svalue && !strcmp(sname, "__name__") && !strcmp(svalue, metric_name)) {
				found = 1;
				break;
			}
		}
	}
	json_decref(root);
	return found;
}

/* Query by metric name only. Do not use {name="…"}: alligator PromQL treats
 * label `name` as __name__ and would look up a metric that does not exist.
 * Callers live in the Linux-only device-tree test below. */
#ifdef __linux__
static int ut_metric_has_label(const char *metric_name, const char *lkey, const char *lval)
{
	metric_query_context *mqc = promql_parser(NULL, (char *)metric_name, strlen(metric_name));
	string *body;
	json_error_t error;
	json_t *root;
	uint64_t obj_size;
	uint64_t i;
	int found = 0;

	if (!mqc)
		return 0;
	body = metric_query_deserialize(1024, mqc, METRIC_SERIALIZER_JSON, 0, NULL, NULL, NULL, NULL, NULL);
	query_context_free(mqc);
	if (!body)
		return 0;
	root = json_loads(body->s, 0, &error);
	string_free(body);
	if (!root)
		return 0;
	obj_size = json_array_size(root);
	for (i = 0; i < obj_size && !found; i++) {
		json_t *metric = json_array_get(root, i);
		json_t *labels;
		const char *sname;
		json_t *value;
		int name_ok = 0;
		int label_ok = 0;

		if (!metric)
			continue;
		labels = json_object_get(metric, "labels");
		if (!labels)
			continue;
		json_object_foreach(labels, sname, value) {
			const char *svalue = json_string_value(value);
			if (!sname || !svalue)
				continue;
			if (!strcmp(sname, "__name__") && !strcmp(svalue, metric_name))
				name_ok = 1;
			if (!strcmp(sname, lkey) && !strcmp(svalue, lval))
				label_ok = 1;
		}
		if (name_ok && label_ok)
			found = 1;
	}
	json_decref(root);
	return found;
}
#endif

#ifdef __linux__
/* network alone must not scrape WireGuard even when $procfs/net/wireguard_dump exists. */
void test_wireguard_skipped_under_network_only(void)
{
	int saved_wg = ac->system_wireguard;
	int saved_net = ac->system_network;

	ac->system_network = 1;
	ac->system_wireguard = 0;
	get_system_metrics();
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		ut_metric_exists("wireguard_device_listen_port{device=\"wg0\"}",
			"wireguard_device_listen_port"));
	ac->system_wireguard = saved_wg;
	ac->system_network = saved_net;
}
#endif

void test_smbios_processor_socket_labels(void)
{
	uint8_t rec1[256];
	uint8_t rec2[256];
	uint8_t rec3[256];
	uint8_t rec4[256];
	size_t len1, len2, len3, len4;
	uint16_t processor_idx = 0;

	/* Two populated sockets with real designations — must not collide. */
	len1 = ut_smbios_type4(rec1, sizeof(rec1), 0x007e, 0x30,
		1, 2, 3, 10, 10, 20, 0, 0, 0,
		"SOCKET 0", "Intel", "Xeon E5-2630 v4");
	len2 = ut_smbios_type4(rec2, sizeof(rec2), 0x0082, 0x30,
		1, 2, 3, 10, 10, 20, 0, 0, 0,
		"SOCKET 1", "Intel", "Xeon E5-2630 v4");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len1 > 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len2 > 0);

	smbios_decode_struct(rec1, &processor_idx);
	smbios_decode_struct(rec2, &processor_idx);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)processor_idx);

	metric_test_run(CMP_EQUAL,
		"processor_thread_count{socket=\"SOCKET 0\"}",
		"processor_thread_count", 20);
	metric_test_run(CMP_EQUAL,
		"processor_thread_count{socket=\"SOCKET 1\"}",
		"processor_thread_count", 20);
	metric_test_run(CMP_EQUAL,
		"processor_core_count{socket=\"SOCKET 0\"}",
		"processor_core_count", 10);
	metric_test_run(CMP_EQUAL,
		"processor_core_count{socket=\"SOCKET 1\"}",
		"processor_core_count", 10);
	metric_test_run(CMP_EQUAL,
		"processor_core_enabled{socket=\"SOCKET 0\"}",
		"processor_core_enabled", 10);

	/* Missing designation → unique fallback CPU 0 / CPU 1. */
	processor_idx = 0;
	len3 = ut_smbios_type4(rec3, sizeof(rec3), 0x0100, 0x30,
		0, 1, 2, 4, 4, 8, 0, 0, 0,
		"Intel", "FallbackCPU", NULL);
	len4 = ut_smbios_type4(rec4, sizeof(rec4), 0x0101, 0x30,
		0, 1, 2, 6, 6, 12, 0, 0, 0,
		"Intel", "FallbackCPU", NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len3 > 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len4 > 0);
	smbios_decode_struct(rec3, &processor_idx);
	smbios_decode_struct(rec4, &processor_idx);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)processor_idx);

	metric_test_run(CMP_EQUAL,
		"processor_thread_count{socket=\"CPU 0\"}",
		"processor_thread_count", 8);
	metric_test_run(CMP_EQUAL,
		"processor_thread_count{socket=\"CPU 1\"}",
		"processor_thread_count", 12);

	/* Whitespace-only designation → same fallback path as missing. */
	processor_idx = 5;
	len1 = ut_smbios_type4(rec1, sizeof(rec1), 0x0150, 0x30,
		1, 2, 3, 2, 2, 4, 0, 0, 0,
		"   ", "Intel", "BlankSocket");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len1 > 0);
	smbios_decode_struct(rec1, &processor_idx);
	metric_test_run(CMP_EQUAL,
		"processor_thread_count{socket=\"CPU 5\"}",
		"processor_thread_count", 4);

	/* 0xFF core/thread/enabled → resolve via *_2 WORD fields. */
	processor_idx = 0;
	len1 = ut_smbios_type4(rec1, sizeof(rec1), 0x0200, 0x30,
		1, 2, 3, 0xFF, 0xFF, 0xFF, 48, 47, 96,
		"CPU1", "Intel", "BigCPU");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len1 > 0);
	smbios_decode_struct(rec1, &processor_idx);
	metric_test_run(CMP_EQUAL,
		"processor_thread_count{socket=\"CPU1\"}",
		"processor_thread_count", 96);
	metric_test_run(CMP_EQUAL,
		"processor_core_count{socket=\"CPU1\"}",
		"processor_core_count", 48);
	metric_test_run(CMP_EQUAL,
		"processor_core_enabled{socket=\"CPU1\"}",
		"processor_core_enabled", 47);

	/* 0xFF without *_2 (length 0x26): omit count metrics, keep status. */
	processor_idx = 0;
	len1 = ut_smbios_type4(rec1, sizeof(rec1), 0x0300, 0x26,
		1, 2, 3, 0xFF, 0xFF, 0xFF, 0, 0, 0,
		"NOCOUNT2", "Intel", "Legacy");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, len1 > 0);
	smbios_decode_struct(rec1, &processor_idx);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		ut_metric_exists("processor_thread_count{socket=\"NOCOUNT2\"}", "processor_thread_count"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		ut_metric_exists("processor_core_count{socket=\"NOCOUNT2\"}", "processor_core_count"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		ut_metric_exists("processor_core_enabled{socket=\"NOCOUNT2\"}", "processor_core_enabled"));
	metric_test_run(CMP_EQUAL,
		"processor_status{socket=\"NOCOUNT2\",status=\"Enabled\"}",
		"processor_status", 1);
}

#ifdef __linux__
static int ut_write_text_file(const char *path, const char *contents)
{
	FILE *fd = fopen(path, "w");
	if (!fd)
		return 0;
	if (fputs(contents, fd) == EOF) {
		fclose(fd);
		return 0;
	}
	fclose(fd);
	return 1;
}

static int ut_uptime_write_stat(const char *dir, uint64_t start_ticks)
{
	char path[PATH_MAX];
	char statline[512];

	snprintf(statline, sizeof(statline),
		"1 (init) S 0 1 1 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 %llu 0 0 0 0\n",
		(unsigned long long)start_ticks);
	snprintf(path, sizeof(path), "%s/1/stat", dir);
	return ut_write_text_file(path, statline);
}

static int ut_uptime_case(const char *dir, const char *uptime, uint64_t start_ticks, uint64_t expect)
{
	char path[PATH_MAX];

	snprintf(path, sizeof(path), "%s/uptime", dir);
	if (!ut_write_text_file(path, uptime) || !ut_uptime_write_stat(dir, start_ticks))
		return 0;
	get_uptime();
	metric_test_run(CMP_EQUAL, "system_uptime_seconds", "system_uptime_seconds", expect);
	return 1;
}

/* Classic LXC: /proc/uptime is the host; subtract PID 1 starttime.
 * lxcfs: FUSE/mountinfo, keep /proc/uptime even if starttime < virtualized uptime. */
static void test_get_uptime_pid1_starttime(void)
{
	char tmpl[] = "/tmp/alligator-uptime-XXXXXX";
	char *dir = mkdtemp(tmpl);
	char path[PATH_MAX];
	char *saved;
	long hz;

	if (!dir || !ac || !ac->system_procfs)
		return;
	hz = linux_user_hz();
	if (hz <= 0) {
		rmdir(dir);
		return;
	}
	snprintf(path, sizeof(path), "%s/1", dir);
	if (mkdir(path, 0755) != 0) {
		rmdir(dir);
		return;
	}

	saved = ac->system_procfs;
	ac->system_procfs = dir;
	ut_uptime_case(dir, "1000000.00 0.00\n", 500000ULL * (uint64_t)hz, 500000);
	ut_uptime_case(dir, "3600.25 0.00\n", 864000ULL * (uint64_t)hz, 3600);

	snprintf(path, sizeof(path), "%s/self", dir);
	if (mkdir(path, 0755) == 0) {
		snprintf(path, sizeof(path), "%s/self/mountinfo", dir);
		if (ut_write_text_file(path,
			"36 25 0:33 /proc/uptime /proc/uptime rw,relatime - fuse.lxcfs /var/lib/lxcfs/proc/uptime rw\n"))
			ut_uptime_case(dir, "604800.00 0.00\n", 259200ULL * (uint64_t)hz, 604800);
	}
	ac->system_procfs = saved;

	snprintf(path, sizeof(path), "%s/self/mountinfo", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/self", dir);
	rmdir(path);
	snprintf(path, sizeof(path), "%s/1/stat", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/uptime", dir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/1", dir);
	rmdir(path);
	rmdir(dir);
}

static void test_get_distribution_name_fallbacks(void)
{
	char tmpl[] = "/tmp/alligator-osrel-XXXXXX";
	char *dir;
	char path[PATH_MAX];
	char *saved;

	if (!ac || !ac->system_etcdir)
		return;
	dir = mkdtemp(tmpl);
	if (!dir)
		return;
	saved = ac->system_etcdir;
	ac->system_etcdir = dir;
	snprintf(path, sizeof(path), "%s/os-release", dir);
	if (ut_write_text_file(path, "NAME=Arch Linux ARM\nBUILD_ID=rolling\n")) {
		get_distribution_name();
		metric_test_run(CMP_EQUAL,
			"os_distribution{os=\"linux\",name=\"Arch Linux ARM\",version=\"rolling\",pretty=\"Arch Linux ARM rolling\"}",
			"os_distribution", 1);
	}
	if (ut_write_text_file(path, "NAME=Foo\nVERSION_ID=12\n")) {
		get_distribution_name();
		metric_test_run(CMP_EQUAL,
			"os_distribution{os=\"linux\",name=\"Foo\",version=\"12\",pretty=\"Foo 12\"}",
			"os_distribution", 1);
	}
	ac->system_etcdir = saved;
	unlink(path);
	rmdir(dir);
}

/* DMI present: skip /proc/device-tree product/serial. DMI absent: emit unique DT labels. */
static void test_device_tree_skipped_when_dmi_present(void)
{
	char tmpl_proc[] = "/tmp/alligator-dt-proc-XXXXXX";
	char tmpl_sys[] = "/tmp/alligator-dt-sys-XXXXXX";
	char *procdir;
	char *sysdir;
	char path[PATH_MAX];
	char *saved_proc;
	char *saved_sys;
	int ok = 1;

	if (!ac || !ac->system_procfs || !ac->system_sysfs)
		return;
	procdir = mkdtemp(tmpl_proc);
	if (!procdir)
		return;
	sysdir = mkdtemp(tmpl_sys);
	if (!sysdir) {
		rmdir(procdir);
		return;
	}

	snprintf(path, sizeof(path), "%s/device-tree", procdir);
	if (mkdir(path, 0755) != 0)
		ok = 0;
	snprintf(path, sizeof(path), "%s/class", sysdir);
	if (ok && mkdir(path, 0755) != 0)
		ok = 0;
	snprintf(path, sizeof(path), "%s/class/dmi", sysdir);
	if (ok && mkdir(path, 0755) != 0)
		ok = 0;
	snprintf(path, sizeof(path), "%s/class/dmi/id", sysdir);
	if (ok && mkdir(path, 0755) != 0)
		ok = 0;

	if (ok) {
		saved_proc = ac->system_procfs;
		saved_sys = ac->system_sysfs;
		ac->system_procfs = procdir;
		ac->system_sysfs = sysdir;

		snprintf(path, sizeof(path), "%s/device-tree/model", procdir);
		ok = ut_write_text_file(path, "DtSkipModel");
		if (ok) {
			snprintf(path, sizeof(path), "%s/device-tree/serial-number", procdir);
			ok = ut_write_text_file(path, "dtbadserial");
		}
		if (ok) {
			snprintf(path, sizeof(path), "%s/class/dmi/id/product_name", sysdir);
			ok = ut_write_text_file(path, "FromDMI");
		}
		if (ok) {
			get_device_tree_info();
			assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
				ut_metric_has_label("system_product_name", "name", "DtSkipModel"));
			assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
				ut_metric_exists("system_serial{serial=\"dtbadserial\"}", "system_serial"));
		}

		snprintf(path, sizeof(path), "%s/class/dmi/id/product_name", sysdir);
		unlink(path);
		snprintf(path, sizeof(path), "%s/device-tree/model", procdir);
		if (ut_write_text_file(path, "DtEmitModel")) {
			snprintf(path, sizeof(path), "%s/device-tree/serial-number", procdir);
			if (ut_write_text_file(path, "dtemitserial")) {
				get_device_tree_info();
				assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
					ut_metric_has_label("system_product_name", "name", "DtEmitModel"));
				assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
					ut_metric_exists("system_serial{serial=\"dtemitserial\"}", "system_serial"));
			}
		}

		ac->system_procfs = saved_proc;
		ac->system_sysfs = saved_sys;
	}

	snprintf(path, sizeof(path), "%s/device-tree/model", procdir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/device-tree/serial-number", procdir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/device-tree", procdir);
	rmdir(path);
	snprintf(path, sizeof(path), "%s/class/dmi/id/product_name", sysdir);
	unlink(path);
	snprintf(path, sizeof(path), "%s/class/dmi/id", sysdir);
	rmdir(path);
	snprintf(path, sizeof(path), "%s/class/dmi", sysdir);
	rmdir(path);
	snprintf(path, sizeof(path), "%s/class", sysdir);
	rmdir(path);
	rmdir(procdir);
	rmdir(sysdir);
}
#endif

static void test_nvme_kelvin_to_celsius(void)
{
	assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 75ULL, nvme_kelvin_to_celsius(348));
	assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0ULL, nvme_kelvin_to_celsius(273));
	assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0ULL, nvme_kelvin_to_celsius(0));
	assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 272ULL, nvme_kelvin_to_celsius(272));
}

static void ut_put_le16(char *buf, size_t off, uint16_t v)
{
	buf[off] = (char)(v & 0xff);
	buf[off + 1] = (char)((v >> 8) & 0xff);
}

static void ut_put_le64(char *buf, size_t off, uint64_t v)
{
	size_t i;
	for (i = 0; i < 8; ++i)
		buf[off + i] = (char)((v >> (8 * i)) & 0xff);
}

static void test_nvme_smart_emit(void)
{
	char data[512];

	memset(data, 0, sizeof(data));
	ut_put_le16(data, 1, 310);
	data[3] = 100;
	data[4] = 5;
	data[5] = 0;
	ut_put_le64(data, 32, 2);
	ut_put_le64(data, 128, 1);
	ut_put_le16(data, 200, 323);
	nvme_smart_emit(data, sizeof(data), "nvme0", "nvme0", "0");
	metric_test_run(CMP_EQUAL, "nvme_temperature_celsius{disk=\"nvme0\",controller=\"nvme0\",nsid=\"0\",sensor=\"composite\"}",
		"nvme_temperature_celsius", 37);
	metric_test_run(CMP_EQUAL, "nvme_spare_available_percent{disk=\"nvme0\",controller=\"nvme0\",nsid=\"0\"}",
		"nvme_spare_available_percent", 100);
	metric_test_run(CMP_EQUAL, "nvme_spare_threshold_percent{disk=\"nvme0\",controller=\"nvme0\",nsid=\"0\"}",
		"nvme_spare_threshold_percent", 5);
	metric_test_run(CMP_EQUAL, "nvme_lifetime_wear_percent{disk=\"nvme0\",controller=\"nvme0\",nsid=\"0\"}",
		"nvme_lifetime_wear_percent", 0);
	metric_test_run(CMP_EQUAL, "nvme_data_transferred_bytes_total{disk=\"nvme0\",controller=\"nvme0\",nsid=\"0\",dir=\"read\"}",
		"nvme_data_transferred_bytes_total", 2 * 1000 * 512);
	metric_test_run(CMP_EQUAL, "nvme_power_on_seconds_total{disk=\"nvme0\",controller=\"nvme0\",nsid=\"0\"}",
		"nvme_power_on_seconds_total", 3600);
	metric_test_run(CMP_EQUAL, "nvme_temperature_celsius{disk=\"nvme0\",controller=\"nvme0\",nsid=\"0\",sensor=\"0\"}",
		"nvme_temperature_celsius", 50);

	memset(data, 0, sizeof(data));
	nvme_smart_emit(data, sizeof(data), "nvme9", "nvme9", "0");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		ut_metric_exists("nvme_temperature_celsius{disk=\"nvme9\",sensor=\"composite\"}", "nvme_temperature_celsius"));
}

#ifdef __linux__
static size_t ut_nlmsg_put(char *buf, size_t off, size_t cap, uint16_t type, uint16_t flags,
	const void *payload, size_t plen)
{
	struct nlmsghdr *nh;
	size_t len = NLMSG_LENGTH(plen);
	size_t aligned = NLMSG_ALIGN(len);

	if (off + aligned > cap)
		return off;
	nh = (struct nlmsghdr *)(buf + off);
	memset(nh, 0, aligned);
	nh->nlmsg_len = (uint32_t)len;
	nh->nlmsg_type = type;
	nh->nlmsg_flags = flags;
	if (plen && payload)
		memcpy((char *)nh + NLMSG_HDRLEN, payload, plen);
	return off + aligned;
}

static void test_wifi_genl_parse_family_ack(void)
{
	char buf[256];
	size_t off = 0;
	struct nlmsgerr ack;
	char reply[64];
	struct genlmsghdr *gh;
	struct nlattr *na;
	uint16_t family = 0x1c;

	memset(&ack, 0, sizeof(ack));
	off = ut_nlmsg_put(buf, off, sizeof(buf), NLMSG_ERROR, 0, &ack, sizeof(ack));

	memset(reply, 0, sizeof(reply));
	gh = (struct genlmsghdr *)reply;
	gh->cmd = CTRL_CMD_NEWFAMILY;
	gh->version = 1;
	na = (struct nlattr *)(reply + GENL_HDRLEN);
	na->nla_type = CTRL_ATTR_FAMILY_ID;
	na->nla_len = (uint16_t)(NLA_HDRLEN + sizeof(family));
	memcpy((char *)na + NLA_HDRLEN, &family, sizeof(family));
	off = ut_nlmsg_put(buf, off, sizeof(buf), GENL_ID_CTRL, 0, reply,
		GENL_HDRLEN + NLA_ALIGN(na->nla_len));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0x1c, wifi_genl_parse_family(buf, off));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, wifi_genl_parse_family(buf, NLMSG_ALIGN(NLMSG_LENGTH(sizeof(ack)))));
}

static void test_wifi_scan_bss_should_emit(void)
{
	unsigned char if_mac[6] = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
	unsigned char neighbor[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
	const char *mode;

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		wifi_scan_bss_should_emit(1, 1, 2, 1, if_mac, 1, if_mac, &mode));
	assert_equal_string(__FILE__, __FUNCTION__, __LINE__, "client", mode);

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		wifi_scan_bss_should_emit(0, 0, 2, 1, if_mac, 1, neighbor, &mode));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		wifi_scan_bss_should_emit(0, 0, 3, 1, if_mac, 1, if_mac, &mode));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		wifi_scan_bss_should_emit(1, 1, 3, 1, if_mac, 1, if_mac, &mode));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		wifi_scan_bss_should_emit(1, 1, 4, 1, if_mac, 1, if_mac, &mode));

	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		wifi_ap_should_emit(3, 1));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		wifi_ap_should_emit(4, 1));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		wifi_ap_should_emit(3, 0));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		wifi_ap_should_emit(2, 1));
}
#endif

void system_test(char *binary) {
	test_perf_functions_config_and_pure();
	test_system_iface_is_veth();
	test_nvml_emit_metrics();
	test_nvml_config_enable();
	test_dcgm_emit_metrics();
	test_dcgm_config_enable();
	test_amdgpu_emit_metrics();
	test_amdgpu_config_enable();
	test_macos_gpu_emit_metrics();
	test_macos_gpu_config_enable();
	test_nfs_config_enable();
	test_wifi_config_enable();
	test_wireguard_config_enable();
	test_zfs_config_enable();
	test_cadvisor_parsers();
	test_perf_events_memory_bandwidth_config();
	test_smbios_processor_socket_labels();
	system_initialize();
	test_nvme_kelvin_to_celsius();
	test_nvme_smart_emit();
    ac->system_procfs = malloc(PATH_MAX + 1);
    ac->system_sysfs = malloc(PATH_MAX + 1);
    ac->system_rundir = malloc(PATH_MAX + 1);
    ac->system_usrdir = malloc(PATH_MAX + 1);
    ac->system_etcdir = malloc(PATH_MAX + 1);

    char *bin_copy = strdup(binary);
    if (!bin_copy) {
        free(ac->system_procfs);
        free(ac->system_sysfs);
        free(ac->system_rundir);
        free(ac->system_usrdir);
        free(ac->system_etcdir);
        ac->system_procfs = ac->system_sysfs = ac->system_rundir = ac->system_usrdir = ac->system_etcdir = NULL;
        return;
    }
    char mockroot[PATH_MAX + 1];
    mockroot[0] = '\0';
    get_local_directory(mockroot, binary, "tests/mock/linux");
    if (!mockroot[0] || access(mockroot, F_OK) != 0) {
        free(bin_copy);
        free(ac->system_procfs);
        free(ac->system_sysfs);
        free(ac->system_rundir);
        free(ac->system_usrdir);
        free(ac->system_etcdir);
        ac->system_procfs = ac->system_sysfs = ac->system_rundir = ac->system_usrdir = ac->system_etcdir = NULL;
        return;
    }

    snprintf(ac->system_procfs, PATH_MAX, "%s/proc", mockroot);
    snprintf(ac->system_sysfs, PATH_MAX, "%s/sys", mockroot);
    snprintf(ac->system_rundir, PATH_MAX, "%s/run", mockroot);
    snprintf(ac->system_usrdir, PATH_MAX, "%s/usr", mockroot);
    snprintf(ac->system_etcdir, PATH_MAX, "%s/etc", mockroot);

#ifdef __linux__
	test_wireguard_skipped_under_network_only();
#endif

    amdgpu_scrape();
#ifdef __APPLE__
    macos_gpu_scrape();
#endif

	char *config = "{  \"system\": { \
        \"base\": {},\
        \"interrupts\": {},\
        \"memory\": {},\
        \"disk\": {},\
        \"network\": {},\
        \"nfs\": {},\
        \"wifi\": {},\
        \"wireguard\": {},\
        \"zfs\": {},\
        \"cadvisor\": {},\
        \"cpuavg\": {\
          \"period\": 5\
        },\
        \"services\": [    ],\
        \"process\": [ \"beam.smp\"  ],\
        \"auditd\": {},\
        \"firewall\": {},\
        \"packages\": []\
      }\
    }";

    http_api_v1(NULL, NULL, config);
#ifdef __linux__
	test_qdisc_parse_attrs_emit();
	test_dcb_parse_ieee_emit();
#endif
    get_system_metrics();
    system_fast_scrape();
    system_slow_scrape();

#ifdef __linux__
    metric_test_run(CMP_EQUAL, "cpu_cstate_seconds_total{cpu=\"0\",state=\"POLL\"}", "cpu_cstate_seconds_total", 1.0);
    metric_test_run(CMP_EQUAL, "cpu_cstate_seconds_total{cpu=\"0\",state=\"C1\"}", "cpu_cstate_seconds_total", 2.5);
    metric_test_run(CMP_EQUAL, "cpu_cstate_seconds_total{cpu=\"0\",state=\"C6\"}", "cpu_cstate_seconds_total", 8.0);
    metric_test_run(CMP_EQUAL, "cpu_cstate_usage_total{cpu=\"0\",state=\"POLL\"}", "cpu_cstate_usage_total", 50);
    metric_test_run(CMP_EQUAL, "cpu_cstate_usage_total{cpu=\"0\",state=\"C1\"}", "cpu_cstate_usage_total", 1000);
    metric_test_run(CMP_EQUAL, "cpu_cstate_usage_total{cpu=\"0\",state=\"C6\"}", "cpu_cstate_usage_total", 200);
    metric_test_run(CMP_EQUAL, "cpu_cstate_disabled{cpu=\"0\",state=\"POLL\"}", "cpu_cstate_disabled", 0);
    metric_test_run(CMP_EQUAL, "cpu_cstate_disabled{cpu=\"0\",state=\"C1\"}", "cpu_cstate_disabled", 0);
    metric_test_run(CMP_EQUAL, "cpu_cstate_disabled{cpu=\"0\",state=\"C6\"}", "cpu_cstate_disabled", 1);
    metric_test_run(CMP_EQUAL, "cpu_cstate_driver{driver=\"intel_idle\"}", "cpu_cstate_driver", 1);
    metric_test_run(CMP_EQUAL, "cpu_cstate_governor{governor=\"menu\"}", "cpu_cstate_governor", 1);
    metric_test_run(CMP_EQUAL, "process_match{name=\"beam.smp\"}", "process_match", 1);
    metric_test_run(CMP_EQUAL, "task_states{state=\"running\"}", "task_states", 1);
    metric_test_run(CMP_EQUAL, "task_states{state=\"uninterruptible\"}", "task_states", 1);
    metric_test_run(CMP_EQUAL, "task_states{state=\"sleeping\"}", "task_states", 5);
    metric_test_run(CMP_EQUAL, "process_states{state=\"sleeping\"}", "process_states", 5);
    metric_test_run(CMP_EQUAL, "process_states{state=\"running\"}", "process_states", 0);
    metric_test_run(CMP_EQUAL, "pressure_waiting_seconds_total{resource=\"cpu\"}", "pressure_waiting_seconds_total", 123456789 / 1000000.0);
    metric_test_run(CMP_EQUAL, "pressure_stalled_seconds_total{resource=\"cpu\"}", "pressure_stalled_seconds_total", 987654321 / 1000000.0);
    metric_test_run(CMP_EQUAL, "pressure_waiting_avg_percent{resource=\"cpu\",window=\"10\"}", "pressure_waiting_avg_percent", 1);
    metric_test_run(CMP_EQUAL, "pressure_waiting_avg_percent{resource=\"cpu\",window=\"60\"}", "pressure_waiting_avg_percent", 2);
    metric_test_run(CMP_EQUAL, "pressure_waiting_avg_percent{resource=\"cpu\",window=\"300\"}", "pressure_waiting_avg_percent", 3);
    metric_test_run(CMP_EQUAL, "pressure_stalled_avg_percent{resource=\"cpu\",window=\"10\"}", "pressure_stalled_avg_percent", 4);
    metric_test_run(CMP_EQUAL, "pressure_stalled_seconds_total{resource=\"irq\"}", "pressure_stalled_seconds_total", 555555555 / 1000000.0);
    metric_test_run(CMP_EQUAL, "pressure_stalled_avg_percent{resource=\"irq\",window=\"60\"}", "pressure_stalled_avg_percent", 8);
    metric_test_run(CMP_EQUAL, "vmstat_pages{stat=\"nr_free_pages\"}", "vmstat_pages", 310331);
    metric_test_run(CMP_EQUAL, "vmstat_total{stat=\"thp_fault_alloc\"}", "vmstat_total", 33);
    metric_test_run(CMP_EQUAL, "vmstat_total{stat=\"pgfault\"}", "vmstat_total", 67152638);
    metric_test_run(CMP_EQUAL, "sysctl_fs{stat=\"inode_nr\"}", "sysctl_fs", 35952);
    metric_test_run(CMP_EQUAL, "sysctl_fs{stat=\"dentry_nr\"}", "sysctl_fs", 64340);
    metric_test_run(CMP_EQUAL, "sysctl_fs{stat=\"aio_nr\"}", "sysctl_fs", 12);
    metric_test_run(CMP_EQUAL, "sysctl_fs{stat=\"aio_max_nr\"}", "sysctl_fs", 65536);
    metric_test_run(CMP_EQUAL, "sysctl_fs{stat=\"super_max\"}", "sysctl_fs", 256);
    metric_test_run(CMP_EQUAL, "ksm{stat=\"pages_shared\"}", "ksm", 100);
    metric_test_run(CMP_EQUAL, "ksm{stat=\"pages_sharing\"}", "ksm", 250);
    metric_test_run(CMP_EQUAL, "ksm{stat=\"pages_unshared\"}", "ksm", 40);
    metric_test_run(CMP_EQUAL, "ksm{stat=\"pages_volatile\"}", "ksm", 10);
    metric_test_run(CMP_EQUAL, "ksm{stat=\"run\"}", "ksm", 1);
    metric_test_run(CMP_EQUAL, "ksm_sleep_seconds", "ksm_sleep_seconds", 0.02);
    metric_test_run(CMP_EQUAL, "ksm{stat=\"general_profit\"}", "ksm", -4096);
    metric_test_run(CMP_EQUAL, "ksm_stat_total{stat=\"full_scans\"}", "ksm_stat_total", 42);
    metric_test_run(CMP_EQUAL, "ksm_stat_total{stat=\"pages_scanned\"}", "ksm_stat_total", 999);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"disksize\"}", "zram_bytes", 134217728);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"orig_data_size\"}", "zram_bytes", 104857600);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"compr_data_size\"}", "zram_bytes", 31457280);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"mem_used_total\"}", "zram_bytes", 33554432);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"mem_limit\"}", "zram_bytes", 0);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"mem_used_max\"}", "zram_bytes", 37748736);
    metric_test_run(CMP_EQUAL, "zram_stat{device=\"zram0\",stat=\"same_pages\"}", "zram_stat", 128);
    metric_test_run(CMP_EQUAL, "zram_stat{device=\"zram0\",stat=\"huge_pages\"}", "zram_stat", 10);
    metric_test_run(CMP_EQUAL, "zram_stat{device=\"zram0\",stat=\"initstate\"}", "zram_stat", 1);
    metric_test_run(CMP_EQUAL, "zram_stat_total{device=\"zram0\",stat=\"pages_compacted\"}", "zram_stat_total", 42);
    metric_test_run(CMP_EQUAL, "zram_stat_total{device=\"zram0\",stat=\"huge_pages_since\"}", "zram_stat_total", 25);
    metric_test_run(CMP_EQUAL, "zram_stat_total{device=\"zram0\",stat=\"failed_reads\"}", "zram_stat_total", 3);
    metric_test_run(CMP_EQUAL, "zram_stat_total{device=\"zram0\",stat=\"failed_writes\"}", "zram_stat_total", 5);
    metric_test_run(CMP_EQUAL, "zram_stat_total{device=\"zram0\",stat=\"invalid_io\"}", "zram_stat_total", 1);
    metric_test_run(CMP_EQUAL, "zram_stat_total{device=\"zram0\",stat=\"notify_free\"}", "zram_stat_total", 100);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"bd_count\"}", "zram_bytes", 10ULL * 4096);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"bd_reads\"}", "zram_bytes", 2ULL * 4096);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram0\",stat=\"bd_writes\"}", "zram_bytes", 8ULL * 4096);
    metric_test_run(CMP_EQUAL, "zram_comp_algorithm{device=\"zram0\",algorithm=\"lz4\"}", "zram_comp_algorithm", 1);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram1\",stat=\"disksize\"}", "zram_bytes", 67108864);
    metric_test_run(CMP_EQUAL, "zram_bytes{device=\"zram1\",stat=\"orig_data_size\"}", "zram_bytes", 4096);
    metric_test_run(CMP_EQUAL, "zram_stat{device=\"zram1\",stat=\"same_pages\"}", "zram_stat", 1);
    metric_test_run(CMP_EQUAL, "zram_stat{device=\"zram1\",stat=\"initstate\"}", "zram_stat", 0);
    metric_test_run(CMP_EQUAL, "zram_stat_total{device=\"zram1\",stat=\"failed_reads\"}", "zram_stat_total", 0);
    metric_test_run(CMP_EQUAL, "zram_comp_algorithm{device=\"zram1\",algorithm=\"lzo-rle\"}", "zram_comp_algorithm", 1);
    metric_test_run(CMP_EQUAL, "system_open_files", "system_open_files", 800);
    metric_test_run(CMP_EQUAL, "max_files", "max_files", 524288);
    metric_test_run(CMP_EQUAL, "softnet_processed_total{cpu=\"0\"}", "softnet_processed_total", 0x123);
    metric_test_run(CMP_EQUAL, "sockstat_sockets_used", "sockstat_sockets_used", 42);
    metric_test_run(CMP_EQUAL, "sockstat_stat_total{protocol=\"TCP\",stat=\"inuse\"}", "sockstat_stat_total", 10);
    metric_test_run(CMP_EQUAL, "sockstat_stat_total{protocol=\"TCP6\",stat=\"inuse\"}", "sockstat_stat_total", 17);
    metric_test_run(CMP_EQUAL, "sockstat_stat_total{protocol=\"UDP6\",stat=\"inuse\"}", "sockstat_stat_total", 9);
    metric_test_run(CMP_EQUAL, "sockstat_stat_total{protocol=\"FRAG6\",stat=\"memory\"}", "sockstat_stat_total", 0);
    metric_test_run(CMP_EQUAL, "tcp_mem_pages{type=\"min\"}", "tcp_mem_pages", 4096);
    metric_test_run(CMP_EQUAL, "tcp_mem_pages{type=\"pressure\"}", "tcp_mem_pages", 8192);
    metric_test_run(CMP_EQUAL, "tcp_mem_pages{type=\"max\"}", "tcp_mem_pages", 16384);
    metric_test_run(CMP_EQUAL, "infiniband_port_state{device=\"mlx5_0\",port=\"1\"}", "infiniband_port_state", 4);
    metric_test_run(CMP_EQUAL, "infiniband_port_phys_state{device=\"mlx5_0\",port=\"1\"}", "infiniband_port_phys_state", 5);
    metric_test_run(CMP_EQUAL, "wireless_quality{ifname=\"wlan0\",type=\"status\"}", "wireless_quality", 0);
    metric_test_run(CMP_EQUAL, "wireless_quality{ifname=\"wlan0\",type=\"link\"}", "wireless_quality", 64);
    metric_test_run(CMP_EQUAL, "wireless_quality{ifname=\"wlan0\",type=\"level\"}", "wireless_quality", -46);
    metric_test_run(CMP_EQUAL, "wireless_quality{ifname=\"wlan0\",type=\"noise\"}", "wireless_quality", -256);
    metric_test_run(CMP_EQUAL, "wireless_discarded_total{ifname=\"wlan0\",type=\"retry\"}", "wireless_discarded_total", 818);
    metric_test_run(CMP_EQUAL, "wireless_discarded_total{ifname=\"wlan0\",type=\"misc\"}", "wireless_discarded_total", 566);
    metric_test_run(CMP_EQUAL, "wireless_quality{ifname=\"wlan1\",type=\"status\"}", "wireless_quality", 1);
    metric_test_run(CMP_EQUAL, "wireless_quality{ifname=\"wlan1\",type=\"level\"}", "wireless_quality", -40);
    metric_test_run(CMP_EQUAL, "wireless_discarded_total{ifname=\"wlan1\",type=\"nwid\"}", "wireless_discarded_total", 1);
    metric_test_run(CMP_EQUAL, "wireless_discarded_total{ifname=\"wlan1\",type=\"beacon\"}", "wireless_discarded_total", 6);
    metric_test_run(CMP_EQUAL, "wifi_interface_frequency_hertz{ifname=\"wlan0\"}", "wifi_interface_frequency_hertz", 2412ULL * 1000000ULL);
    metric_test_run(CMP_EQUAL, "wifi_station_info{ifname=\"wlan0\",bssid=\"aa:bb:cc:dd:ee:ff\",ssid=\"ExampleNet\",mode=\"client\"}", "wifi_station_info", 1);
    metric_test_run(CMP_EQUAL, "wifi_station_signal_dbm{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_signal_dbm", -45);
    metric_test_run(CMP_EQUAL, "wifi_station_receive_bytes_total{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_receive_bytes_total", 1000);
    metric_test_run(CMP_EQUAL, "wifi_station_transmit_bytes_total{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_transmit_bytes_total", 2000);
    metric_test_run(CMP_EQUAL, "wifi_station_transmit_retries_total{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_transmit_retries_total", 3);
    metric_test_run(CMP_EQUAL, "wifi_station_connected_seconds_total{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_connected_seconds_total", 3600);
    metric_test_run(CMP_EQUAL, "wifi_station_inactive_seconds{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_inactive_seconds", 0.1);
    metric_test_run(CMP_EQUAL, "wifi_station_receive_bits_per_second{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_receive_bits_per_second", 130ULL * 100000ULL);
    metric_test_run(CMP_EQUAL, "wifi_station_transmit_bits_per_second{ifname=\"wlan0\",mac=\"11:22:33:44:55:66\"}", "wifi_station_transmit_bits_per_second", 144ULL * 100000ULL);
    metric_test_run(CMP_EQUAL, "nfs_server_threads_count", "nfs_server_threads_count", 8);
    metric_test_run(CMP_EQUAL, "nfs_mount_age_seconds{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\"}", "nfs_mount_age_seconds", 78);
    metric_test_run(CMP_EQUAL, "nfs_mount_bytes_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",type=\"read\"}", "nfs_mount_bytes_total", 143698);
    metric_test_run(CMP_EQUAL, "nfs_mount_bytes_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",type=\"server_read\"}", "nfs_mount_bytes_total", 23907);
    metric_test_run(CMP_EQUAL, "nfs_mount_event_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",type=\"inode_revalidate\"}", "nfs_mount_event_total", 6);
    metric_test_run(CMP_EQUAL, "nfs_mount_event_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",type=\"dnode_revalidate\"}", "nfs_mount_event_total", 306);
    metric_test_run(CMP_EQUAL, "nfs_mount_transport_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",protocol=\"tcp\",type=\"sends\"}", "nfs_mount_transport_total", 125);
    metric_test_run(CMP_EQUAL, "nfs_mount_transport_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",protocol=\"tcp\",type=\"bind\"}", "nfs_mount_transport_total", 2);
    metric_test_run(CMP_EQUAL, "nfs_mount_transport_idle_seconds{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",protocol=\"tcp\"}", "nfs_mount_transport_idle_seconds", 10);
    metric_test_run(CMP_EQUAL, "nfs_mount_transport_max_slots{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",protocol=\"tcp\"}", "nfs_mount_transport_max_slots", 3);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",operation=\"GETATTR\",type=\"ops\"}", "nfs_mount_ops_total", 6);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_seconds_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",operation=\"GETATTR\",type=\"rtt\"}", "nfs_mount_ops_seconds_total", 0.004);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",operation=\"WRITE\",type=\"trans\"}", "nfs_mount_ops_total", 2);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_seconds_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",operation=\"WRITE\",type=\"exe\"}", "nfs_mount_ops_seconds_total", 0.015);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_total{export=\"server.example.org:/export\",mountpoint=\"/mnt/nfs\",operation=\"READDIRPLUS\",type=\"ops\"}", "nfs_mount_ops_total", 3);
    metric_test_run(CMP_EQUAL, "nfs_mount_age_seconds{export=\"192.168.1.1:/srv/v4\",mountpoint=\"/mnt/nfs4\"}", "nfs_mount_age_seconds", 100);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_total{export=\"192.168.1.1:/srv/v4\",mountpoint=\"/mnt/nfs4\",operation=\"READ\",type=\"ops\"}", "nfs_mount_ops_total", 1298);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_seconds_total{export=\"192.168.1.1:/srv/v4\",mountpoint=\"/mnt/nfs4\",operation=\"READ\",type=\"rtt\"}", "nfs_mount_ops_seconds_total", 79386 / 1000.0);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_total{export=\"192.168.1.1:/srv/v4\",mountpoint=\"/mnt/nfs4\",operation=\"ACCESS\",type=\"ops\"}", "nfs_mount_ops_total", 10);
    metric_test_run(CMP_EQUAL, "nfs_mount_bytes_total{export=\"192.168.1.1:/srv/v4\",mountpoint=\"/mnt/nfs4\",type=\"write\"}", "nfs_mount_bytes_total", 20);
    metric_test_run(CMP_EQUAL, "nfs_mount_transport_total{export=\"udp.example.org:/udp\",mountpoint=\"/mnt/udp\",protocol=\"udp\",type=\"sends\"}", "nfs_mount_transport_total", 50);
    metric_test_run(CMP_EQUAL, "nfs_mount_ops_total{export=\"udp.example.org:/udp\",mountpoint=\"/mnt/udp\",operation=\"READ\",type=\"ops\"}", "nfs_mount_ops_total", 1);
    metric_test_run(CMP_EQUAL, "zfs_arc_bytes{stat=\"size\"}", "zfs_arc_bytes", 1603939792);
    metric_test_run(CMP_EQUAL, "zfs_arc_bytes{stat=\"c\"}", "zfs_arc_bytes", 1643208777);
    metric_test_run(CMP_EQUAL, "zfs_arc_bytes{stat=\"c_min\"}", "zfs_arc_bytes", 33554432);
    metric_test_run(CMP_EQUAL, "zfs_arc_bytes{stat=\"mru_size\"}", "zfs_arc_bytes", 402593792);
    metric_test_run(CMP_EQUAL, "zfs_arc_bytes{stat=\"memory_available_bytes\"}", "zfs_arc_bytes", -12345);
    metric_test_run(CMP_EQUAL, "zfs_arc_stat{stat=\"hits\"}", "zfs_arc_stat", 8772612);
    metric_test_run(CMP_EQUAL, "zfs_arc_stat{stat=\"misses\"}", "zfs_arc_stat", 604635);
    metric_test_run(CMP_EQUAL, "zfs_arc_stat{stat=\"memory_throttle_count\"}", "zfs_arc_stat", 0);
    metric_test_run(CMP_EQUAL, "zfs_dmu_tx_stat{stat=\"dmu_tx_assigned\"}", "zfs_dmu_tx_stat", 3532844);
    metric_test_run(CMP_EQUAL, "zfs_dmu_tx_stat{stat=\"dmu_tx_dirty_throttle\"}", "zfs_dmu_tx_stat", 5);
    metric_test_run(CMP_EQUAL, "zfs_zil_stat{stat=\"zil_commit_count\"}", "zfs_zil_stat", 10);
    metric_test_run(CMP_EQUAL, "zfs_zil_stat{stat=\"zil_itx_count\"}", "zfs_zil_stat", 42);
    metric_test_run(CMP_EQUAL, "zfs_zpool_state{pool=\"pool1\",state=\"online\"}", "zfs_zpool_state", 1);
    metric_test_run(CMP_EQUAL, "zfs_zpool_state{pool=\"pool1\",state=\"degraded\"}", "zfs_zpool_state", 0);
    metric_test_run(CMP_EQUAL, "zfs_zpool_state{pool=\"pool2\",state=\"degraded\"}", "zfs_zpool_state", 1);
    metric_test_run(CMP_EQUAL, "zfs_zpool_state{pool=\"pool2\",state=\"online\"}", "zfs_zpool_state", 0);
    metric_test_run(CMP_EQUAL, "swap_device_bytes{device=\"/dev/dm-1\",type=\"size\"}", "swap_device_bytes", 1048572ULL * 1024);
    metric_test_run(CMP_EQUAL, "schedstat_run_seconds_total{cpu=\"0\"}", "schedstat_run_seconds_total", 1.0);
    metric_test_run(CMP_EQUAL, "schedstat_runqueue_seconds_total{cpu=\"0\"}", "schedstat_runqueue_seconds_total", 0.2);
    metric_test_run(CMP_EQUAL, "schedstat_run_periods_total{cpu=\"0\"}", "schedstat_run_periods_total", 3000);
    metric_test_run(CMP_EQUAL, "slabinfo_objects{slab=\"kmalloc-64\",type=\"active\"}", "slabinfo_objects", 100);
    metric_test_run(CMP_EQUAL, "softirq_stat_total{cpu=\"0\",type=\"hi\"}", "softirq_stat_total", 1);
    metric_test_run(CMP_EQUAL, "entropy_available_bits", "entropy_available_bits", 256);
    metric_test_run(CMP_EQUAL, "selinux_enforce_mode", "selinux_enforce_mode", 1);
    metric_test_run(CMP_EQUAL, "bonding_slaves{master=\"bond0\",type=\"total\"}", "bonding_slaves", 2);
    metric_test_run(CMP_EQUAL, "arp_entries{device=\"eth0\"}", "arp_entries", 2);
    metric_test_run(CMP_EQUAL, "ipvs_stat_total{stat=\"connections\"}", "ipvs_stat_total", 42);
    metric_test_run(CMP_EQUAL, "zoneinfo_stat_total{node=\"0\",zone=\"DMA\",stat=\"pages_free\"}", "zoneinfo_stat_total", 100);
    metric_test_run(CMP_EQUAL, "zoneinfo_stat_total{node=\"0\",zone=\"DMA\",stat=\"protection_0\"}", "zoneinfo_stat_total", 0);
    metric_test_run(CMP_EQUAL, "zoneinfo_stat_total{node=\"0\",zone=\"DMA\",stat=\"protection_4\"}", "zoneinfo_stat_total", 7631);
    metric_test_run(CMP_EQUAL, "zoneinfo_stat_total{node=\"0\",zone=\"DMA\",stat=\"start_pfn\"}", "zoneinfo_stat_total", 1);
    metric_test_run(CMP_EQUAL, "zoneinfo_stat_total{node=\"0\",zone=\"DMA\",stat=\"vm_stats_threshold\"}", "zoneinfo_stat_total", 7);
    metric_test_run(CMP_EQUAL, "zoneinfo_stat_total{node=\"0\",zone=\"DMA32\",stat=\"start_pfn\"}", "zoneinfo_stat_total", 1048576);
    metric_test_run(CMP_EQUAL, "zoneinfo_stat_total{node=\"0\",zone=\"DMA32\",stat=\"vm_stats_threshold\"}", "zoneinfo_stat_total", 42);
    get_rapl_stats();
    metric_test_run(CMP_EQUAL, "rapl_energy_joules_total{name=\"intel-rapl:0\"}", "rapl_energy_joules_total", 5);
    metric_test_run(CMP_EQUAL, "rapl_energy_joules_total{name=\"intel-rapl:0:0\"}", "rapl_energy_joules_total", 2);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"total\"}", "memory_usage_hw_bytes", 2036900ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"free\"}", "memory_usage_hw_bytes", 1241324ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"usage\"}", "memory_usage_hw_bytes", (2036900ULL - 1439972ULL) * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"active_file\"}", "memory_usage_hw_bytes", 248552ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"inactive_file\"}", "memory_usage_hw_bytes", 57980ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"kreclaimable\"}", "memory_usage_hw_bytes", 48000ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"sreclaimable\"}", "memory_usage_hw_bytes", 47452ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"sunreclaim\"}", "memory_usage_hw_bytes", 33700ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"kernel_stack\"}", "memory_usage_hw_bytes", 10816ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"pagetables\"}", "memory_usage_hw_bytes", 5436ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"anon_pages\"}", "memory_usage_hw_bytes", 357316ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"mlocked\"}", "memory_usage_hw_bytes", 0);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"hardware_corrupted\"}", "memory_usage_hw_bytes", 0);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"sec_page_tables\"}", "memory_usage_hw_bytes", 0);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"commit_limit\"}", "memory_usage_hw_bytes", 2067020ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"direct_map4k\"}", "memory_usage_hw_bytes", 105900ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_hw_bytes{type=\"huge_pages_total\"}", "memory_usage_hw_bytes", 8);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"active_file\"}", "memory_usage_bytes", 248552ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"inactive_file\"}", "memory_usage_bytes", 57980ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"kreclaimable\"}", "memory_usage_bytes", 48000ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"sreclaimable\"}", "memory_usage_bytes", 47452ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"sunreclaim\"}", "memory_usage_bytes", 33700ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"kernel_stack\"}", "memory_usage_bytes", 10816ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"pagetables\"}", "memory_usage_bytes", 5436ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"anon_pages\"}", "memory_usage_bytes", 357316ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"free\"}", "memory_usage_bytes", 1241324ULL * 1024);
    metric_test_run(CMP_EQUAL, "memory_usage_bytes{type=\"total\"}", "memory_usage_bytes", 2036900ULL * 1024);
    metric_test_run(CMP_EQUAL, "numa_node_stat_total{node=\"node0\",stat=\"numa_hit\"}", "numa_node_stat_total", 1000);
    metric_test_run(CMP_EQUAL, "hugepages_total", "hugepages_total", 8);
    metric_test_run(CMP_EQUAL, "hugepages_free", "hugepages_free", 6);
    metric_test_run(CMP_EQUAL, "hugepages_size_bytes", "hugepages_size_bytes", 2048ULL * 1024);
    metric_test_run(CMP_EQUAL, "anon_hugepages_bytes", "anon_hugepages_bytes", 2048ULL * 1024);
    metric_test_run(CMP_EQUAL, "hugepages_nr{size=\"2048kB\",type=\"total\"}", "hugepages_nr", 8);
    metric_test_run(CMP_EQUAL, "network_stat_total{proto=\"Ip6\",stat=\"InReceives\"}", "network_stat_total", 100);
    metric_test_run(CMP_EQUAL, "synproxy_stat_total{stat=\"entries\"}", "synproxy_stat_total", 10);
    metric_test_run(CMP_EQUAL, "raid_rebuild_percent{array=\"md4\"}", "raid_rebuild_percent", 42.5);
    metric_test_run(CMP_EQUAL, "raid_rebuild_finish_seconds{array=\"md4\"}", "raid_rebuild_finish_seconds", 72.0);
    metric_test_run(CMP_EQUAL, "raid_rebuild_speed_bytes{array=\"md4\"}", "raid_rebuild_speed_bytes", 12345ULL * 1024);
    metric_test_run(CMP_EQUAL, "bonding_lacp{master=\"bond0\",stat=\"mode\"}", "bonding_lacp", 4);
    metric_test_run(CMP_EQUAL, "bonding_lacp{master=\"bond0\",stat=\"ad_num_ports\"}", "bonding_lacp", 2);
    metric_test_run(CMP_EQUAL, "cpu_frequency_hertz{cpu=\"0\",type=\"scaling_cur\"}", "cpu_frequency_hertz", 1800000.0 * 1000.0);
    metric_test_run(CMP_EQUAL, "cpu_throttle_count{cpu=\"0\"}", "cpu_throttle_count", 3);
    metric_test_run(CMP_EQUAL, "cpu_throttle_seconds_total{cpu=\"0\"}", "cpu_throttle_seconds_total", 1.5);
    metric_test_run(CMP_EQUAL, "hwmon_power_watt{name=\"intel5500\",component=\"PKG\",hwmon=\"hwmon0\"}", "hwmon_power_watt", 25.0);
    metric_test_run(CMP_EQUAL, "hwmon_fan_rpm{name=\"intel5500\",component=\"fan1\",hwmon=\"hwmon0\"}", "hwmon_fan_rpm", 1200);
    metric_test_run(CMP_EQUAL, "hwmon_voltage_volt{name=\"intel5500\",component=\"VCC\",hwmon=\"hwmon0\"}", "hwmon_voltage_volt", 3.38);
    metric_test_run(CMP_EQUAL, "core_temperature_celsius{name=\"intel5500\",component=\"temp1\",hwmon=\"hwmon0\"}", "core_temperature_celsius", 75);
    metric_test_run(CMP_EQUAL, "core_temperature_celsius{name=\"coretemp\",component=\"Core 0\",hwmon=\"hwmon1\"}", "core_temperature_celsius", 26);
    metric_test_run(CMP_EQUAL, "hwmon_pwm{name=\"intel5500\",component=\"pwm1\",hwmon=\"hwmon0\"}", "hwmon_pwm", 128);
    metric_test_run(CMP_EQUAL, "hwmon_alarm{name=\"intel5500\",component=\"VCC\",hwmon=\"hwmon0\",alarm=\"lcrit\"}", "hwmon_alarm", 1);
    metric_test_run(CMP_EQUAL, "thermal_zone_celsius{zone=\"cpu-thermal\",device=\"thermal_zone0\"}", "thermal_zone_celsius", 49);
    metric_test_run(CMP_EQUAL, "thermal_trip_celsius{zone=\"cpu-thermal\",type=\"critical\",point=\"0\"}", "thermal_trip_celsius", 110);
    metric_test_run(CMP_EQUAL, "thermal_trip_celsius{zone=\"cpu-thermal\",type=\"active\",point=\"1\"}", "thermal_trip_celsius", 50);
    metric_test_run(CMP_EQUAL, "cooling_device_state{device=\"cooling_device0\",type=\"pwm-fan\"}", "cooling_device_state", 1);
    metric_test_run(CMP_EQUAL, "cooling_device_max{device=\"cooling_device0\",type=\"pwm-fan\"}", "cooling_device_max", 4);
    metric_test_run(CMP_EQUAL, "raspberrypi_throttled", "raspberrypi_throttled", 0x50000);
    metric_test_run(CMP_EQUAL, "raspberrypi_throttled_now{reason=\"under_voltage\"}", "raspberrypi_throttled_now", 0);
    metric_test_run(CMP_EQUAL, "raspberrypi_throttled_occurred{reason=\"under_voltage\"}", "raspberrypi_throttled_occurred", 1);
    metric_test_run(CMP_EQUAL, "raspberrypi_throttled_occurred{reason=\"throttled\"}", "raspberrypi_throttled_occurred", 1);
    metric_test_run(CMP_EQUAL, "system_uptime_seconds", "system_uptime_seconds", 194556);
    test_get_uptime_pid1_starttime();
    test_nvme_kelvin_to_celsius();
    test_wifi_genl_parse_family_ack();
    test_wifi_scan_bss_should_emit();
    metric_test_run(CMP_EQUAL, "disk_io_bytes_total{dev=\"sda\",op=\"read\"}", "disk_io_bytes_total", 3842695.0 * 512);
    metric_test_run(CMP_EQUAL, "disk_io_bytes_total{dev=\"sda1\",op=\"read\"}", "disk_io_bytes_total", 208.0 * 512);
    metric_test_run(CMP_EQUAL, "disk_io_bytes_total{dev=\"nvme0n1\",op=\"read\"}", "disk_io_bytes_total", 100.0 * 512);
    metric_test_run(CMP_EQUAL, "disk_io_bytes_total{dev=\"nvme0n1p1\",op=\"read\"}", "disk_io_bytes_total", 50.0 * 512);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        ut_metric_has_label("cpu_frequency_hertz", "cpu", "1"));
    metric_test_run(CMP_EQUAL, "os_distribution{os=\"linux\",name=\"CentOS Linux\",version=\"7 (Core)\",pretty=\"CentOS Linux 7 (Core)\"}", "os_distribution", 1);
    test_get_distribution_name_fallbacks();
    metric_test_run(CMP_EQUAL, "system_product_name{name=\"Raspberry Pi 5 Model B Rev 1.1\"}", "system_product_name", 1);
    metric_test_run(CMP_EQUAL, "system_serial{serial=\"deadbeefcafebabe\"}", "system_serial", 1);
    test_device_tree_skipped_when_dmi_present();
    metric_test_run(CMP_EQUAL, "lvm_lv_size_bytes{vg=\"vg0\",lv=\"lvroot\",device=\"dm-10\"}", "lvm_lv_size_bytes", 1048576);
    metric_test_run(CMP_EQUAL, "wireguard_device_listen_port{device=\"wg0\"}", "wireguard_device_listen_port", 51820);
    metric_test_run(CMP_EQUAL, "wireguard_device_peers{device=\"wg0\"}", "wireguard_device_peers", 1);
    metric_test_run(CMP_EQUAL, "wireguard_peer_rx_bytes{device=\"wg0\",public_key=\"xyzpubkey=\"}", "wireguard_peer_rx_bytes", 1000);
#else
    metric_test_run(CMP_GREATER, "process_match", "process_match", -1);
#endif
    metric_test_run(CMP_GREATER, "cpu_time_seconds_total{type=\"user\"}", "cpu_time_seconds_total", 0);
#ifdef __linux__
    metric_test_run(CMP_GREATER, "cpu_time_seconds_total{type=\"softirq\"}", "cpu_time_seconds_total", 0);
#endif
    metric_test_run(CMP_GREATER, "cpu_time_seconds_total{type=\"idle\"}", "cpu_time_seconds_total", 0);
    metric_test_run(CMP_GREATER, "cpu_time_core_seconds_total{type=\"user\"}", "cpu_time_core_seconds_total", 0);
    metric_test_run(CMP_GREATER, "cpu_time_core_seconds_total{type=\"idle\"}", "cpu_time_core_seconds_total", 0);
    metric_test_run(CMP_GREATER, "cpu_cores", "cpu_cores", 0);

    metric_test_run(CMP_EQUAL, "amdgpu_gpu_count", "amdgpu_gpu_count", 1);
    metric_test_run(CMP_EQUAL,
        "amdgpu_utilization_gpu_percent{name=\"Radeon RX 6800 XT\",index=\"0\",pci=\"0000:03:00.0\",unique_id=\"0123456789abcdef\"}",
        "amdgpu_utilization_gpu_percent", 37);
    metric_test_run(CMP_EQUAL,
        "amdgpu_memory_vram_used_bytes{name=\"Radeon RX 6800 XT\",index=\"0\",pci=\"0000:03:00.0\",unique_id=\"0123456789abcdef\"}",
        "amdgpu_memory_vram_used_bytes", 2147483648.0);
    metric_test_run(CMP_EQUAL,
        "amdgpu_clocks_sclk_mhz{name=\"Radeon RX 6800 XT\",index=\"0\",pci=\"0000:03:00.0\",unique_id=\"0123456789abcdef\"}",
        "amdgpu_clocks_sclk_mhz", 1801);
    metric_test_run(CMP_EQUAL,
        "amdgpu_power_average_watt{name=\"Radeon RX 6800 XT\",index=\"0\",pci=\"0000:03:00.0\",unique_id=\"0123456789abcdef\"}",
        "amdgpu_power_average_watt", 85);
    metric_test_run(CMP_EQUAL,
        "amdgpu_temperature_celsius{name=\"Radeon RX 6800 XT\",index=\"0\",pci=\"0000:03:00.0\",unique_id=\"0123456789abcdef\",sensor=\"edge\"}",
        "amdgpu_temperature_celsius", 45);
#ifdef __APPLE__
    metric_test_run(CMP_GREATER, "macos_gpu_gpu_count", "macos_gpu_gpu_count", 0);
    metric_test_run(CMP_GREATER, "macos_gpu_core_count", "macos_gpu_core_count", 0);
#endif

    free(bin_copy);
}
