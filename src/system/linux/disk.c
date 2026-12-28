#ifdef __linux__
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/nvme_ioctl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include "common/selector.h"
#include "common/logs.h"
#include "main.h"
#include "system/linux/disk.h"
extern aconf *ac;

#define NVME_NSID_BROADCAST 0xffffffffu
#define SMART_LEN 512

static void nvme_log_ioctl(const char *fn, const char *dev, int ret, int level)
{
	if (ret < 0)
		carglog(ac->system_carg, level, "%s path ioctl error: %s: %s\n", fn, dev, strerror(errno));
	else
		carglog(ac->system_carg, level, "%s path ioctl error: %s: nvme status 0x%x\n", fn, dev, ret);
}

uint64_t nvme_ioctl_stat(char *dev, char *controller, char *disk, uint8_t *lpa) {
	int fd = open(dev, O_RDWR);
	if (fd < 0) {
	    carglog(ac->system_carg, L_ERROR, "%s path open error: %s: %s\n", __FUNCTION__, dev, strerror(errno));
		return 0;
	}

	char buf[4096] = {0};
	struct nvme_admin_cmd mib = {0};
	mib.opcode = 0x06; // identify
	mib.nsid = 0;
	mib.addr = (__u64) buf;
	mib.data_len = sizeof(buf);
	mib.cdw10 = 1; // controller

	int ret = ioctl(fd, NVME_IOCTL_ADMIN_CMD, &mib);
	close(fd);
	if (ret) {
		nvme_log_ioctl(__FUNCTION__, dev, ret, L_ERROR);
		return 0;
	}

	if (lpa)
		*lpa = (uint8_t)buf[261];

	uint64_t val = 1;
	char serial[21];
	char model[41];
	char firmware[9];
	strlcpy(model, buf+24, 41);
	strlcpy(serial, buf+4, 21);
	strlcpy(firmware, buf+64, 9);

    //uint64_t size = to_uint64(buf);
    //uint64_t capacity = to_uint64(buf + 8);
    //uint64_t utilization = to_uint64(buf + 16);
	/* NVMe Identify WCTEMP/CCTEMP are Kelvin; 0 means not reported. */
	uint64_t composite_temp_warn_thresh = nvme_kelvin_to_celsius(to_uint16(buf + 266));
	uint64_t composite_temp_crit_thresh = nvme_kelvin_to_celsius(to_uint16(buf + 268));
	uint64_t ns_count = to_uint32(buf + 516);
	uint64_t capacity_total = to_uint128(buf + 280);
	uint64_t capacity_unalloc = to_uint128(buf + 296);

	metric_add_labels3("disk_model", &val, DATATYPE_UINT, ac->system_carg, "model", trim_whitespaces(model), "disk", disk, "controller", controller);
	metric_add_labels3("disk_serial", &val, DATATYPE_UINT, ac->system_carg, "serial", trim_whitespaces(serial), "disk", disk, "controller", controller);
	metric_add_labels3("disk_firmware", &val, DATATYPE_UINT, ac->system_carg, "firmware", trim_whitespaces(firmware), "disk", disk, "controller", controller);
	metric_add_labels4("nvme_temperature_threshold_celsius", &composite_temp_warn_thresh, DATATYPE_UINT, ac->system_carg, "model", trim_whitespaces(model), "disk", disk, "kind", "warning", "controller", controller);
	metric_add_labels4("nvme_temperature_threshold_celsius", &composite_temp_crit_thresh, DATATYPE_UINT, ac->system_carg, "model", trim_whitespaces(model), "disk", disk, "kind", "critical", "controller", controller);
	metric_add_labels3("nvme_total_namespace_count", &ns_count, DATATYPE_UINT, ac->system_carg, "model", trim_whitespaces(model), "disk", disk, "controller", controller);
	metric_add_labels2("disk_size_bytes", &capacity_total, DATATYPE_UINT, ac->system_carg, "disk", disk, "controller", controller);
	metric_add_labels2("disk_unallocated_bytes", &capacity_unalloc, DATATYPE_UINT, ac->system_carg, "disk", disk, "controller", controller);
	//metric_add_labels2("nvme_ns_capacity_bytes", &capacity, DATATYPE_UINT, ac->system_carg, "disk", disk, "controller", controller);
	//metric_add_labels2("nvme_ns_utilization_bytes", &utilization, DATATYPE_UINT, ac->system_carg, "disk", disk, "controller", controller);
	//metric_add_labels2("nvme_ns_size_bytes", &size, DATATYPE_UINT, ac->system_carg, "disk", disk, "controller", controller);
	return 1;
}

static int nvme_smart_ioctl(int fd, uint32_t nsid, char *data)
{
	struct nvme_admin_cmd cmd = {
		.opcode = 0x02,
		.nsid = nsid,
		.addr = (__u64)data,
		.data_len = SMART_LEN,
		.cdw10 = 0x007F0002,
	};

	memset(data, 0, SMART_LEN);
	return ioctl(fd, NVME_IOCTL_ADMIN_CMD, &cmd);
}

int nvme_smart_get(char *dev, char *controller, char *disk, uint32_t nsid, int nsid_label, int level) {
	int fd;
	int ret;
	char data[SMART_LEN];
	char nsid_str[16];

	fd = open(dev, O_RDWR);
	if (fd < 0) {
	    carglog(ac->system_carg, level, "%s path open error: %s: %s\n", __FUNCTION__, dev, strerror(errno));
		return 0;
	}

	if (nsid_label < 0) {
		int nsid_id = ioctl(fd, NVME_IOCTL_ID);
		if (nsid_id < 0) {
			close(fd);
			carglog(ac->system_carg, level, "%s path ioctl error: %s: %s\n", __FUNCTION__, dev, strerror(errno));
			return 0;
		}
		nsid = (uint32_t)nsid_id;
		nsid_label = nsid_id;
	}

	ret = nvme_smart_ioctl(fd, nsid, data);
	if (ret && nsid == NVME_NSID_BROADCAST)
		ret = nvme_smart_ioctl(fd, 0, data);
	close(fd);
	if (ret) {
		nvme_log_ioctl(__FUNCTION__, dev, ret, level);
		return 0;
	}

	snprintf(nsid_str, sizeof(nsid_str), "%d", nsid_label);
	nvme_smart_emit(data, SMART_LEN, controller, disk, nsid_str);
	return 1;
}

uint64_t nvme_info()
{
	carglog(ac->system_carg, L_TRACE, "system scrape metrics: disks: nvme\n");

	int disk_num = 0;

	char classpath[255];
	snprintf(classpath, 255, "%s/class/nvme", ac->system_sysfs);
	DIR *dir_controller = opendir(classpath);
	struct dirent *controller;
	if (!dir_controller)
	{
		return 0;
	}

	while((controller = readdir(dir_controller)))
	{
		if ( controller->d_name[0] == '.' )
			continue;

		char controllersyspath[2048];
		snprintf(controllersyspath, 2047, "%s/%s", classpath, controller->d_name);

		char controllerpath[2048];
		snprintf(controllerpath, 2047, "%s/%s", "/dev", controller->d_name);

		struct dirent *disk;
		DIR *dir_disk = opendir(controllersyspath);
		if (!dir_disk)
			continue;

		carglog(ac->system_carg, L_TRACE, "nvme scrape controller: %s from dev %s\n", controller->d_name, controllerpath);
		{
			uint8_t lpa = 0;

			disk_num += nvme_ioctl_stat(controllerpath, controller->d_name, controller->d_name, &lpa);
			nvme_smart_get(controllerpath, controller->d_name, controller->d_name, NVME_NSID_BROADCAST, 0, L_ERROR);
			while((disk = readdir(dir_disk)))
			{
				if ( strncmp(disk->d_name, controller->d_name, strlen(controller->d_name)) )
					continue;
				if (!(lpa & 0x1))
					continue;

				char diskpath[2048];
				snprintf(diskpath, 2047, "%s/%s", "/dev", disk->d_name);
				carglog(ac->system_carg, L_TRACE, "nvme scrape disk: %s from dev %s\n", disk->d_name, diskpath);
				nvme_smart_get(diskpath, controller->d_name, disk->d_name, 0, -1, L_DEBUG);
			}
		}
		closedir(dir_disk);
	}
	closedir(dir_controller);

	return disk_num;
}

uint64_t block_info()
{
	struct dirent *entry;
	DIR *dp;
	uint64_t val = 1;

	dp = opendir("/sys/class/block/");
	if (!dp)
		return 0;

	uint64_t disks_num = 0;
	while((entry = readdir(dp)))
	{
		if (entry->d_name[0] == '.')
			continue;
		if (strpbrk(entry->d_name, "0123456789"))
			continue;

		char blockpath[512];
		snprintf(blockpath, 511, "/sys/class/block/%s/device/model", entry->d_name);
		string *disk_model = get_file_content(blockpath, 0);
		if (disk_model)
		{
			++disks_num;
			disk_model->s[strcspn(disk_model->s, "\n\r")] = 0;
			metric_add_labels2("disk_model", &val, DATATYPE_UINT, ac->system_carg, "model", disk_model->s, "disk", entry->d_name);
			string_free(disk_model);
		}
	}
	closedir(dp);

	return disks_num;
}

void disks_info() {
	uint64_t disks_num = 0;
	disks_num += block_info();
	disks_num += nvme_info();
	metric_add_auto("disk_devices", &disks_num, DATATYPE_UINT, ac->system_carg);
}
#endif
