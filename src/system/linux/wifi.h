#pragma once

#ifdef __linux__

#include <stddef.h>

void get_wifi_stats(void);
void wifi_parse_dump(const char *buf, size_t size);
int wifi_genl_parse_family(const void *buf, size_t len);
/* 1 = emit wifi_station_info from GET_SCAN, *mode_out set; 0 = skip.
 * Status-less BSS entries are never exported: neighbor scans stay out, and AP
 * identity comes from GET_INTERFACE instead of the scan cache. */
int wifi_scan_bss_should_emit(int have_bss_status, uint32_t bss_status, uint32_t iftype,
	int have_if_mac, const unsigned char if_mac[6],
	int have_bss_mac, const unsigned char bss_mac[6], const char **mode_out);
/* 1 = emit AP wifi_station_info from GET_INTERFACE. AP_VLAN is not a BSS. */
int wifi_ap_should_emit(uint32_t iftype, int have_if_mac);

#endif
