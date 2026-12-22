#pragma once

#include <stddef.h>

#define GZIP_MAX_COMPRESSED_DEFAULT (4u * 1024u * 1024u)
#define GZIP_MAX_INFLATED_DEFAULT (16u * 1024u * 1024u)

/* Inflate one gzip member into out[0..out_max). Rejects truncated input,
 * non-gzip data, output past out_max, and trailing bytes after the member.
 * Returns 0 on success and sets *out_len. Returns -1 on error. */
int gzip_inflate(const char *in, size_t in_len, char *out, size_t out_max, size_t *out_len);

/* Same checks, plus independent caps on compressed input and inflated output.
 * On success *out is malloc'd (caller free()) and *out_len is set. */
int gzip_inflate_alloc(const char *in, size_t in_len, size_t in_max, size_t out_max,
	char **out, size_t *out_len);

/* Compress one gzip member. Returns 0 on success. Used by unit tests. */
int gzip_deflate(const char *in, size_t in_len, char *out, size_t out_max, size_t *out_len);

/* Inspect HTTP headers for Content-Encoding.
 * 0 = absent or identity, 1 = gzip, -1 = present and not gzip. */
int gzip_http_content_encoding(const char *headers);

/* If Content-Encoding is gzip, inflate into *owned and point use/use_len at it.
 * Returns 0 on success (including no gzip), 415 for another encoding, 400 if
 * inflate fails. Caller free()s *owned when non-NULL. */
int gzip_http_maybe_inflate(const char *headers, const char *body, size_t body_size,
	size_t in_max, size_t out_max, char **owned, const char **use, size_t *use_len);
