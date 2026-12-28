#pragma once

#ifdef __linux__

#include <stddef.h>

void get_wifi_stats(void);
void wifi_parse_dump(const char *buf, size_t size);
int wifi_genl_parse_family(const void *buf, size_t len);
/* 1 = emit wifi_station_info, *mode_out set; 0 = skip (neighbor scan / incomplete iface). */
int wifi_scan_bss_should_emit(int have_bss_status, uint32_t bss_status, uint32_t iftype,
	int have_if_mac, const unsigned char if_mac[6],
	int have_bss_mac, const unsigned char bss_mac[6], const char **mode_out);

#endif
