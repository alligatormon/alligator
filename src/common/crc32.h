#pragma once
#include <stdint.h>

unsigned int xcrc32 (const unsigned char *buf, int len, unsigned int init);
/* Distinct from zlib's crc32 so gzip inflate/deflate can link libz. */
uint64_t alligator_crc32(const char *buf, uint32_t len, uint32_t init);
uint64_t crc32_get(const char *buf);
#ifndef crc32
#define crc32 alligator_crc32
#endif
