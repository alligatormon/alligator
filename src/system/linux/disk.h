#pragma once
#ifdef __linux__
#include <stdint.h>
uint64_t nvme_kelvin_to_celsius(uint64_t kelvin);
#endif
void disks_info();
