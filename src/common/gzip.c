#include "common/gzip.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

int gzip_inflate(const char *in, size_t in_len, char *out, size_t out_max, size_t *out_len)
{
	z_stream zs;
	int rc;

	if (out_len)
		*out_len = 0;
	if (!in || !in_len || !out || !out_max || !out_len)
		return -1;
	if (in_len > 0xffffffffu || out_max > 0xffffffffu)
		return -1;

	memset(&zs, 0, sizeof(zs));
	if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK)
		return -1;

	zs.next_in = (Bytef *)in;
	zs.avail_in = (uInt)in_len;
	zs.next_out = (Bytef *)out;
	zs.avail_out = (uInt)out_max;

	for (;;) {
		rc = inflate(&zs, Z_NO_FLUSH);
		if (rc == Z_STREAM_END)
			break;
		if (rc != Z_OK) {
			inflateEnd(&zs);
			return -1;
		}
		if (zs.avail_out == 0) {
			inflateEnd(&zs);
			return -1;
		}
		if (zs.avail_in == 0) {
			inflateEnd(&zs);
			return -1;
		}
	}

	if (zs.avail_in != 0) {
		inflateEnd(&zs);
		return -1;
	}

	*out_len = out_max - zs.avail_out;
	inflateEnd(&zs);
	return 0;
}

int gzip_deflate(const char *in, size_t in_len, char *out, size_t out_max, size_t *out_len)
{
	z_stream zs;
	int rc;

	if (out_len)
		*out_len = 0;
	if (!in || !out || !out_max || !out_len)
		return -1;
	if (in_len > 0xffffffffu || out_max > 0xffffffffu)
		return -1;

	memset(&zs, 0, sizeof(zs));
	if (deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
		return -1;

	zs.next_in = (Bytef *)in;
	zs.avail_in = (uInt)in_len;
	zs.next_out = (Bytef *)out;
	zs.avail_out = (uInt)out_max;
	rc = deflate(&zs, Z_FINISH);
	if (rc != Z_STREAM_END) {
		deflateEnd(&zs);
		return -1;
	}
	*out_len = out_max - zs.avail_out;
	deflateEnd(&zs);
	return 0;
}

int gzip_inflate_alloc(const char *in, size_t in_len, size_t in_max, size_t out_max,
	char **out, size_t *out_len)
{
	z_stream zs;
	char *buf;
	size_t cap;
	int rc;

	if (out)
		*out = NULL;
	if (out_len)
		*out_len = 0;
	if (!out || !out_len || !in_max || !out_max)
		return -1;
	if (!in || !in_len || in_len > in_max)
		return -1;
	if (in_len > 0xffffffffu || out_max > 0xffffffffu)
		return -1;

	cap = in_len * 4;
	if (cap < 4096)
		cap = 4096;
	if (cap > out_max)
		cap = out_max;

	buf = malloc(cap);
	if (!buf)
		return -1;

	memset(&zs, 0, sizeof(zs));
	if (inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
		free(buf);
		return -1;
	}

	zs.next_in = (Bytef *)in;
	zs.avail_in = (uInt)in_len;
	zs.next_out = (Bytef *)buf;
	zs.avail_out = (uInt)cap;

	for (;;) {
		rc = inflate(&zs, Z_NO_FLUSH);
		if (rc == Z_STREAM_END)
			break;
		if (rc != Z_OK) {
			inflateEnd(&zs);
			free(buf);
			return -1;
		}
		if (zs.avail_out == 0) {
			size_t used = cap;
			size_t ncap;
			char *nbuf;

			if (cap >= out_max) {
				inflateEnd(&zs);
				free(buf);
				return -1;
			}
			ncap = cap * 2;
			if (ncap > out_max)
				ncap = out_max;
			nbuf = realloc(buf, ncap);
			if (!nbuf) {
				inflateEnd(&zs);
				free(buf);
				return -1;
			}
			buf = nbuf;
			cap = ncap;
			zs.next_out = (Bytef *)(buf + used);
			zs.avail_out = (uInt)(cap - used);
			continue;
		}
		if (zs.avail_in == 0) {
			inflateEnd(&zs);
			free(buf);
			return -1;
		}
	}

	if (zs.avail_in != 0) {
		inflateEnd(&zs);
		free(buf);
		return -1;
	}

	*out_len = cap - zs.avail_out;
	inflateEnd(&zs);
	*out = buf;
	return 0;
}

static int gzip_header_name_at(const char *headers, size_t i)
{
	static const char name[] = "content-encoding:";
	size_t k;

	for (k = 0; name[k]; k++) {
		unsigned char c;
		unsigned char e = (unsigned char)name[k];
		if (!headers[i + k])
			return 0;
		c = (unsigned char)headers[i + k];
		if (c >= 'A' && c <= 'Z')
			c = (unsigned char)(c - 'A' + 'a');
		if (c != e)
			return 0;
	}
	return 1;
}

int gzip_http_content_encoding(const char *headers)
{
	size_t i;
	const char *p;
	const char *end;
	char token[32];
	size_t tlen;

	if (!headers || !headers[0])
		return 0;

	for (i = 0; headers[i]; i++) {
		if (i != 0 && headers[i - 1] != '\n')
			continue;
		if (!gzip_header_name_at(headers, i))
			continue;
		p = headers + i + 17;
		while (*p == ' ' || *p == '\t')
			p++;
		end = p;
		while (*end && *end != '\r' && *end != '\n')
			end++;
		while (end > p && (end[-1] == ' ' || end[-1] == '\t'))
			end--;
		tlen = (size_t)(end - p);
		if (!tlen || tlen >= sizeof(token))
			return -1;
		memcpy(token, p, tlen);
		token[tlen] = '\0';
		for (i = 0; token[i]; i++) {
			if (token[i] >= 'A' && token[i] <= 'Z')
				token[i] = (char)(token[i] - 'A' + 'a');
		}
		if (!strcmp(token, "identity"))
			return 0;
		if (!strcmp(token, "gzip"))
			return 1;
		return -1;
	}
	return 0;
}

int gzip_http_maybe_inflate(const char *headers, const char *body, size_t body_size,
	size_t in_max, size_t out_max, char **owned, const char **use, size_t *use_len)
{
	int enc;
	char *inflated = NULL;
	size_t inflated_len = 0;

	if (owned)
		*owned = NULL;
	if (use)
		*use = body;
	if (use_len)
		*use_len = body_size;

	enc = gzip_http_content_encoding(headers);
	if (enc < 0)
		return 415;
	if (enc == 0)
		return 0;
	if (!body || !body_size)
		return 400;
	if (gzip_inflate_alloc(body, body_size, in_max, out_max, &inflated, &inflated_len) != 0)
		return 400;
	if (owned)
		*owned = inflated;
	else
		free(inflated);
	if (use)
		*use = owned ? *owned : inflated;
	if (use_len)
		*use_len = inflated_len;
	return 0;
}
