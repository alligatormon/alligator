#pragma once
#include <stddef.h>
#include <stdint.h>

uint64_t nvme_kelvin_to_celsius(uint64_t kelvin);
void nvme_smart_emit(const char *data, size_t len, char *controller, char *disk, char *nsid);
void disks_info();
