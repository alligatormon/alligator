#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "common/selector.h"
#include "main.h"
#include "system/linux/disk.h"

extern aconf *ac;

uint64_t nvme_kelvin_to_celsius(uint64_t kelvin)
{
	if (kelvin >= 273)
		return kelvin - 273;
	return kelvin;
}

void nvme_smart_emit(const char *data, size_t len, char *controller, char *disk, char *nsid)
{
	uint16_t kelvin;
	uint64_t temperature;
	uint64_t spare_avail_pct;
	uint64_t spare_thresh_pct;
	uint64_t wear_pct;
	uint64_t status_crit_endurance_group;
	uint64_t data_read;
	uint64_t data_written;
	uint64_t cmds_read;
	uint64_t cmds_write;
	uint64_t controller_busy_time;
	uint64_t power_cycles;
	uint64_t power_on_seconds;
	uint64_t power_cycles_unsafe;
	uint64_t data_errors;
	uint64_t total_errors;
	uint64_t temp_warn_time;
	uint64_t temp_crit_time;
	uint8_t i;
	uint8_t j;

	if (!data || len < 512 || !controller || !disk || !nsid || !ac || !ac->system_carg)
		return;

	kelvin = to_uint16((char *)data + 1);
	if (kelvin) {
		temperature = nvme_kelvin_to_celsius(kelvin);
		metric_add_labels4("nvme_temperature_celsius", &temperature, DATATYPE_UINT, ac->system_carg,
			"disk", disk, "controller", controller, "nsid", nsid, "sensor", "composite");
	}

	spare_avail_pct = (unsigned char)data[3];
	metric_add_labels3("nvme_spare_available_percent", &spare_avail_pct, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	spare_thresh_pct = (unsigned char)data[4];
	metric_add_labels3("nvme_spare_threshold_percent", &spare_thresh_pct, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	wear_pct = (unsigned char)data[5];
	metric_add_labels3("nvme_lifetime_wear_percent", &wear_pct, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	status_crit_endurance_group = (unsigned char)data[6];
	metric_add_labels3("nvme_failing_endurance_group", &status_crit_endurance_group, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	data_read = to_uint64((char *)data + 32) * 1000 * 512;
	metric_add_labels4("nvme_data_transferred_bytes_total", &data_read, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "dir", "read");

	data_written = to_uint64((char *)data + 48) * 1000 * 512;
	metric_add_labels4("nvme_data_transferred_bytes_total", &data_written, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "dir", "write");

	cmds_read = to_uint64((char *)data + 64);
	metric_add_labels4("nvme_commands_total", &cmds_read, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "dir", "read");

	cmds_write = to_uint64((char *)data + 80);
	metric_add_labels4("nvme_commands_total", &cmds_write, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "dir", "write");

	controller_busy_time = to_uint64((char *)data + 96) * 60;
	metric_add_labels3("nvme_controller_busy_seconds_total", &controller_busy_time, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	power_cycles = to_uint64((char *)data + 112);
	metric_add_labels3("nvme_power_cycles_total", &power_cycles, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	power_on_seconds = to_uint64((char *)data + 128) * 3600;
	metric_add_labels3("nvme_power_on_seconds_total", &power_on_seconds, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	power_cycles_unsafe = to_uint64((char *)data + 144);
	metric_add_labels3("nvme_power_cycles_unsafe_total", &power_cycles_unsafe, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid);

	data_errors = to_uint64((char *)data + 160);
	metric_add_labels4("nvme_errors_total", &data_errors, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "kind", "data");

	total_errors = to_uint64((char *)data + 176);
	metric_add_labels4("nvme_errors_total", &total_errors, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "kind", "total");

	temp_warn_time = (uint64_t)to_uint32((char *)data + 192) * 60;
	metric_add_labels4("nvme_temperature_over_threshold_seconds_total", &temp_warn_time, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "kind", "warning");

	temp_crit_time = (uint64_t)to_uint32((char *)data + 196) * 60;
	metric_add_labels4("nvme_temperature_over_threshold_seconds_total", &temp_crit_time, DATATYPE_UINT, ac->system_carg,
		"disk", disk, "controller", controller, "nsid", nsid, "kind", "critical");

	for (i = 0, j = 200; i < 8 && j < 216; ++i, j += 2) {
		char sensor[4];
		uint16_t sensor_k = to_uint16((char *)data + j);
		uint64_t sensor_c;

		if (!sensor_k)
			break;
		snprintf(sensor, sizeof(sensor), "%u", (unsigned)i);
		sensor_c = nvme_kelvin_to_celsius(sensor_k);
		metric_add_labels4("nvme_temperature_celsius", &sensor_c, DATATYPE_UINT, ac->system_carg,
			"disk", disk, "controller", controller, "nsid", nsid, "sensor", sensor);
	}
}
