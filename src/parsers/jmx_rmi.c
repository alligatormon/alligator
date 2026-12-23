#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "common/strlcpy.h"
#include "parsers/jmx_conf.h"
#include "parsers/jmx_rmi.h"

#define JMX_MAX_PACKET (64 * 1024 * 1024)
#define JMX_MAX_HANDLES 524288
#define JMX_MAX_DEPTH 48
#define JMX_MAX_FIELDS 96
#define JMX_MAX_ELEMS 100000

#define TC_NULL 0x70
#define TC_REFERENCE 0x71
#define TC_CLASSDESC 0x72
#define TC_OBJECT 0x73
#define TC_STRING 0x74
#define TC_ARRAY 0x75
#define TC_CLASS 0x76
#define TC_BLOCKDATA 0x77
#define TC_ENDBLOCKDATA 0x78
#define TC_RESET 0x79
#define TC_BLOCKDATALONG 0x7a
#define TC_EXCEPTION 0x7b
#define TC_LONGSTRING 0x7c
#define TC_PROXYCLASSDESC 0x7d
#define TC_ENUM 0x7e
#define BASE_HANDLE 0x7e0000

#define SC_WRITE_METHOD 0x01
#define SC_SERIALIZABLE 0x02
#define SC_EXTERNALIZABLE 0x04
#define SC_BLOCK_DATA 0x08

#define JRMI_MAGIC 0x4a524d49
#define JRMP_STREAM 0x4b
#define JRMP_ACK 0x4e
#define JRMP_CALL 0x50
#define JRMP_RETURN 0x51
#define JRMP_PING 0x52
#define JRMP_PINGACK 0x53

#define REGISTRY_LOOKUP_OP 2
#define REGISTRY_INTERFACE_HASH 4905912898345647071LL
#define HASH_NEWCLIENT (-1089742558549201240LL)
#define HASH_QUERYNAMES 9152567528369059802LL
#define HASH_GETMBEANINFO (-7404813916326233354LL)
#define HASH_GETATTRIBUTES 6285293806596348999LL
#define HASH_GETATTRIBUTE (-1089783104982388203LL)
#define JMX_MAX_FLATTEN 8
#define HASH_CLOSE (-4742752445160157748LL)

enum {
	JV_NULL = 0,
	JV_STR,
	JV_I64,
	JV_F64,
	JV_BOOL,
	JV_OBJ,
	JV_ARR,
	JV_STUB
};

typedef struct jv jv;
typedef struct jfield jfield;
typedef struct jcls jcls;

struct jfield {
	char type;
	char *name;
	char *cls;
};

struct jcls {
	char *name;
	int64_t uid;
	uint8_t flags;
	int nfields;
	int proxy;
	jfield *fields;
	jcls *super;
};

struct jv {
	int kind;
	char *cls;
	char *s;
	int64_t i;
	double f;
	int b;
	char **fn;
	jv **fv;
	int nf;
	jv **el;
	int nel;
	uint8_t *ann;
	size_t ann_len;
	char host[256];
	int port;
	int ssl;
	uint8_t objid[32];
	size_t objid_len;
};

typedef struct {
	uint8_t *p;
	size_t n;
	size_t cap;
} buf;

typedef struct {
	int is_class;
	void *ptr;
} ser_handle;

typedef struct {
	const uint8_t *p;
	const uint8_t *end;
	ser_handle *handles;
	int nhandles;
	int caphandles;
	jv **owned;
	int nowned;
	int capowned;
	jcls **classes;
	int nclasses;
	int capclasses;
	int depth;
	char err[256];
} rd;

static void seterr(char *err, size_t errsz, const char *msg)
{
	if (err && errsz)
		strlcpy(err, msg ? msg : "error", errsz);
}

static int buf_reserve(buf *b, size_t add)
{
	size_t need;
	uint8_t *np;

	if (add > (size_t)JMX_MAX_PACKET || b->n > (size_t)JMX_MAX_PACKET - add)
		return 0;
	need = b->n + add;
	if (b->p && need <= b->cap)
		return 1;
	if (!b->p) {
		b->n = 0;
		if (b->cap < need)
			b->cap = 0;
	}
	if (b->cap == 0)
		b->cap = 256;
	while (b->cap < need) {
		if (b->cap > (size_t)JMX_MAX_PACKET / 2)
			return 0;
		b->cap *= 2;
	}
	np = realloc(b->p, b->cap);
	if (!np)
		return 0;
	b->p = np;
	return 1;
}

static int buf_put(buf *b, const void *src, size_t n)
{
	if (!buf_reserve(b, n))
		return 0;
	memcpy(b->p + b->n, src, n);
	b->n += n;
	return 1;
}

static int buf_u8(buf *b, uint8_t v)
{
	return buf_put(b, &v, 1);
}

static int buf_u16(buf *b, uint16_t v)
{
	uint8_t t[2];
	t[0] = (uint8_t)(v >> 8);
	t[1] = (uint8_t)v;
	return buf_put(b, t, 2);
}

static int buf_u32(buf *b, uint32_t v)
{
	uint8_t t[4];
	t[0] = (uint8_t)(v >> 24);
	t[1] = (uint8_t)(v >> 16);
	t[2] = (uint8_t)(v >> 8);
	t[3] = (uint8_t)v;
	return buf_put(b, t, 4);
}

static int buf_u64(buf *b, uint64_t v)
{
	uint8_t t[8];
	int i;

	for (i = 0; i < 8; i++)
		t[i] = (uint8_t)(v >> (56 - 8 * i));
	return buf_put(b, t, 8);
}

/* Modified UTF-8 length and bytes, matching DataOutput.writeUTF. */
static int mutf_encode(const char *s, uint8_t **out, size_t *outlen)
{
	const unsigned char *p = (const unsigned char *)(s ? s : "");
	size_t len = 0;
	uint8_t *bufp;
	size_t o = 0;

	while (*p) {
		unsigned char c = *p++;
		if (c == 0)
			len += 2;
		else if (c < 0x80)
			len += 1;
		else
			len += 1;
	}
	/* Recompute properly from UTF-8 input. */
	p = (const unsigned char *)(s ? s : "");
	len = 0;
	while (*p) {
		uint32_t cp;
		unsigned char c = *p;
		if (c < 0x80) {
			cp = c;
			p += 1;
		} else if ((c & 0xe0) == 0xc0 && p[1]) {
			cp = ((uint32_t)(c & 0x1f) << 6) | (p[1] & 0x3f);
			p += 2;
		} else if ((c & 0xf0) == 0xe0 && p[1] && p[2]) {
			cp = ((uint32_t)(c & 0x0f) << 12) | ((uint32_t)(p[1] & 0x3f) << 6) | (p[2] & 0x3f);
			p += 3;
		} else if ((c & 0xf8) == 0xf0 && p[1] && p[2] && p[3]) {
			cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(p[1] & 0x3f) << 12) |
			     ((uint32_t)(p[2] & 0x3f) << 6) | (p[3] & 0x3f);
			p += 4;
		} else {
			return 0;
		}
		if (cp == 0)
			len += 2;
		else if (cp < 0x80)
			len += 1;
		else if (cp < 0x800)
			len += 2;
		else if (cp < 0x10000)
			len += 3;
		else
			len += 6;
	}
	if (len > 65535)
		return 0;
	bufp = malloc(len ? len : 1);
	if (!bufp)
		return 0;
	p = (const unsigned char *)(s ? s : "");
	while (*p) {
		uint32_t cp;
		unsigned char c = *p;
		if (c < 0x80) {
			cp = c;
			p += 1;
		} else if ((c & 0xe0) == 0xc0) {
			cp = ((uint32_t)(c & 0x1f) << 6) | (p[1] & 0x3f);
			p += 2;
		} else if ((c & 0xf0) == 0xe0) {
			cp = ((uint32_t)(c & 0x0f) << 12) | ((uint32_t)(p[1] & 0x3f) << 6) | (p[2] & 0x3f);
			p += 3;
		} else {
			cp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(p[1] & 0x3f) << 12) |
			     ((uint32_t)(p[2] & 0x3f) << 6) | (p[3] & 0x3f);
			p += 4;
		}
		if (cp == 0) {
			bufp[o++] = 0xc0;
			bufp[o++] = 0x80;
		} else if (cp < 0x80) {
			bufp[o++] = (uint8_t)cp;
		} else if (cp < 0x800) {
			bufp[o++] = (uint8_t)(0xc0 | (cp >> 6));
			bufp[o++] = (uint8_t)(0x80 | (cp & 0x3f));
		} else if (cp < 0x10000) {
			bufp[o++] = (uint8_t)(0xe0 | (cp >> 12));
			bufp[o++] = (uint8_t)(0x80 | ((cp >> 6) & 0x3f));
			bufp[o++] = (uint8_t)(0x80 | (cp & 0x3f));
		} else {
			uint32_t hi = 0xd800 + (((cp - 0x10000) >> 10) & 0x3ff);
			uint32_t lo = 0xdc00 + ((cp - 0x10000) & 0x3ff);
			bufp[o++] = (uint8_t)(0xe0 | (hi >> 12));
			bufp[o++] = (uint8_t)(0x80 | ((hi >> 6) & 0x3f));
			bufp[o++] = (uint8_t)(0x80 | (hi & 0x3f));
			bufp[o++] = (uint8_t)(0xe0 | (lo >> 12));
			bufp[o++] = (uint8_t)(0x80 | ((lo >> 6) & 0x3f));
			bufp[o++] = (uint8_t)(0x80 | (lo & 0x3f));
		}
	}
	*out = bufp;
	*outlen = len;
	return 1;
}

static int buf_utf(buf *b, const char *s)
{
	uint8_t *enc = NULL;
	size_t n = 0;
	int ok;

	if (!mutf_encode(s, &enc, &n))
		return 0;
	ok = buf_u16(b, (uint16_t)n) && buf_put(b, enc, n);
	free(enc);
	return ok;
}

static int buf_string(buf *b, const char *s)
{
	uint8_t *enc = NULL;
	size_t n = 0;
	int ok;

	if (!mutf_encode(s, &enc, &n))
		return 0;
	if (n > 65535) {
		free(enc);
		return 0;
	}
	ok = buf_u8(b, TC_STRING) && buf_u16(b, (uint16_t)n) && buf_put(b, enc, n);
	free(enc);
	return ok;
}

static int buf_classdesc(buf *b, const char *name, int64_t uid, uint8_t flags)
{
	/* MarshalOutputStream.annotateClass writes a codebase location object, usually null. */
	return buf_u8(b, TC_CLASSDESC) && buf_utf(b, name) && buf_u64(b, (uint64_t)uid) &&
	       buf_u8(b, flags) && buf_u16(b, 0) && buf_u8(b, TC_NULL) &&
	       buf_u8(b, TC_ENDBLOCKDATA) && buf_u8(b, TC_NULL);
}

static int ser_header(buf *b)
{
	return buf_u8(b, 0xac) && buf_u8(b, 0xed) && buf_u16(b, 5);
}

int jmx_ser_write_object_name(uint8_t **out, size_t *outlen, const char *name)
{
	buf b = {0};

	if (!out || !outlen || !name)
		return 0;
	if (!ser_header(&b) || !buf_u8(&b, TC_OBJECT) ||
	    !buf_classdesc(&b, "javax.management.ObjectName", 1081892073854801359LL,
			   SC_SERIALIZABLE | SC_WRITE_METHOD) ||
	    !buf_string(&b, name) || !buf_u8(&b, TC_ENDBLOCKDATA)) {
		free(b.p);
		return 0;
	}
	*out = b.p;
	*outlen = b.n;
	return 1;
}

int jmx_ser_write_marshalled_null(uint8_t **out, size_t *outlen)
{
	buf b = {0};

	if (!out || !outlen)
		return 0;
	/* Field order is primitive hash, then locBytes, objBytes. Null query stores null arrays and hash 13. */
	if (!ser_header(&b) || !buf_u8(&b, TC_OBJECT) || !buf_u8(&b, TC_CLASSDESC) ||
	    !buf_utf(&b, "java.rmi.MarshalledObject") || !buf_u64(&b, 8988374069173025854ULL) ||
	    !buf_u8(&b, SC_SERIALIZABLE) || !buf_u16(&b, 3) ||
	    !buf_u8(&b, 'I') || !buf_utf(&b, "hash") ||
	    !buf_u8(&b, '[') || !buf_utf(&b, "locBytes") || !buf_string(&b, "[B") ||
	    !buf_u8(&b, '[') || !buf_utf(&b, "objBytes") || !buf_u8(&b, TC_REFERENCE) ||
	    !buf_u32(&b, BASE_HANDLE + 1) ||
	    !buf_u8(&b, TC_NULL) || !buf_u8(&b, TC_ENDBLOCKDATA) || !buf_u8(&b, TC_NULL) ||
	    !buf_u32(&b, 13) || !buf_u8(&b, TC_NULL) || !buf_u8(&b, TC_NULL)) {
		free(b.p);
		return 0;
	}
	*out = b.p;
	*outlen = b.n;
	return 1;
}

static int buf_string_array(buf *b, char **items, int n)
{
	int i;

	/* RMI MarshalOutputStream annotates every class with a codebase object,
	 * usually null. Plain ObjectOutputStream omits that null. */
	if (!buf_u8(b, TC_ARRAY) || !buf_u8(b, TC_CLASSDESC) || !buf_utf(b, "[Ljava.lang.String;") ||
	    !buf_u64(b, (uint64_t)-5921575005990323385LL) || !buf_u8(b, SC_SERIALIZABLE) ||
	    !buf_u16(b, 0) || !buf_u8(b, TC_NULL) || !buf_u8(b, TC_ENDBLOCKDATA) || !buf_u8(b, TC_NULL) ||
	    !buf_u32(b, (uint32_t)n))
		return 0;
	for (i = 0; i < n; i++) {
		if (!buf_string(b, items[i]))
			return 0;
	}
	return 1;
}

static void rd_fail(rd *r, const char *msg)
{
	if (!r->err[0])
		strlcpy(r->err, msg, sizeof(r->err));
}

static int rd_need(rd *r, size_t n)
{
	if ((size_t)(r->end - r->p) < n) {
		rd_fail(r, "truncated java serialization stream");
		return 0;
	}
	return 1;
}

static int rd_u8(rd *r, uint8_t *v)
{
	if (!rd_need(r, 1))
		return 0;
	*v = *r->p++;
	return 1;
}

static int rd_u16(rd *r, uint16_t *v)
{
	if (!rd_need(r, 2))
		return 0;
	*v = (uint16_t)((r->p[0] << 8) | r->p[1]);
	r->p += 2;
	return 1;
}

static int rd_u32(rd *r, uint32_t *v)
{
	if (!rd_need(r, 4))
		return 0;
	*v = ((uint32_t)r->p[0] << 24) | ((uint32_t)r->p[1] << 16) | ((uint32_t)r->p[2] << 8) | r->p[3];
	r->p += 4;
	return 1;
}

static int rd_u64(rd *r, uint64_t *v)
{
	int i;
	uint64_t x = 0;

	if (!rd_need(r, 8))
		return 0;
	for (i = 0; i < 8; i++)
		x = (x << 8) | r->p[i];
	r->p += 8;
	*v = x;
	return 1;
}

/* ObjectOutputStream writes call/return primitives as block data, not raw bytes. */
static int rd_block_bytes(rd *r, uint8_t *dst, size_t need)
{
	size_t got = 0;

	while (got < need) {
		uint8_t tc;
		uint32_t blen = 0;
		size_t take;

		if (!rd_u8(r, &tc))
			return 0;
		if (tc == TC_BLOCKDATA) {
			uint8_t b;
			if (!rd_u8(r, &b))
				return 0;
			blen = b;
		} else if (tc == TC_BLOCKDATALONG) {
			if (!rd_u32(r, &blen))
				return 0;
		} else {
			rd_fail(r, "jmx return header is not block data");
			return 0;
		}
		if (!blen || blen > need - got) {
			rd_fail(r, "jmx return header block length");
			return 0;
		}
		if (!rd_need(r, blen))
			return 0;
		take = blen;
		memcpy(dst + got, r->p, take);
		r->p += take;
		got += take;
	}
	return 1;
}

static char *mutf_decode(const uint8_t *in, size_t n)
{
	char *out = malloc(n * 2 + 1);
	size_t i = 0, o = 0;

	if (!out)
		return NULL;
	while (i < n) {
		uint32_t cp;
		uint8_t c = in[i];
		if (c < 0x80) {
			cp = c;
			i += 1;
		} else if ((c & 0xe0) == 0xc0 && i + 1 < n) {
			cp = ((uint32_t)(c & 0x1f) << 6) | (in[i + 1] & 0x3f);
			i += 2;
		} else if ((c & 0xf0) == 0xe0 && i + 2 < n) {
			cp = ((uint32_t)(c & 0x0f) << 12) | ((uint32_t)(in[i + 1] & 0x3f) << 6) | (in[i + 2] & 0x3f);
			i += 3;
			if (cp >= 0xd800 && cp <= 0xdbff && i + 2 < n && (in[i] & 0xf0) == 0xe0) {
				uint32_t lo = ((uint32_t)(in[i] & 0x0f) << 12) | ((uint32_t)(in[i + 1] & 0x3f) << 6) |
					      (in[i + 2] & 0x3f);
				if (lo >= 0xdc00 && lo <= 0xdfff) {
					cp = 0x10000 + (((cp - 0xd800) << 10) | (lo - 0xdc00));
					i += 3;
				}
			}
		} else {
			free(out);
			return NULL;
		}
		if (cp < 0x80) {
			out[o++] = (char)cp;
		} else if (cp < 0x800) {
			out[o++] = (char)(0xc0 | (cp >> 6));
			out[o++] = (char)(0x80 | (cp & 0x3f));
		} else if (cp < 0x10000) {
			out[o++] = (char)(0xe0 | (cp >> 12));
			out[o++] = (char)(0x80 | ((cp >> 6) & 0x3f));
			out[o++] = (char)(0x80 | (cp & 0x3f));
		} else {
			out[o++] = (char)(0xf0 | (cp >> 18));
			out[o++] = (char)(0x80 | ((cp >> 12) & 0x3f));
			out[o++] = (char)(0x80 | ((cp >> 6) & 0x3f));
			out[o++] = (char)(0x80 | (cp & 0x3f));
		}
	}
	out[o] = 0;
	return out;
}

static char *rd_utf(rd *r)
{
	uint16_t n;
	char *s;

	if (!rd_u16(r, &n) || !rd_need(r, n))
		return NULL;
	s = mutf_decode(r->p, n);
	r->p += n;
	if (!s)
		rd_fail(r, "invalid modified UTF-8");
	return s;
}

static int rd_own(rd *r, jv *v)
{
	jv **np;

	if (r->nowned == r->capowned) {
		int cap = r->capowned ? r->capowned * 2 : 64;
		np = realloc(r->owned, (size_t)cap * sizeof(*np));
		if (!np)
			return 0;
		r->owned = np;
		r->capowned = cap;
	}
	r->owned[r->nowned++] = v;
	return 1;
}

static jv *jv_new(rd *r, int kind)
{
	jv *v = calloc(1, sizeof(*v));

	if (!v || !rd_own(r, v)) {
		free(v);
		rd_fail(r, "out of memory");
		return NULL;
	}
	v->kind = kind;
	return v;
}

static int rd_handle(rd *r, void *ptr, int is_class)
{
	ser_handle *np;

	if (r->nhandles >= JMX_MAX_HANDLES) {
		char msg[96];
		snprintf(msg, sizeof(msg), "too many serialization handles (limit %d)", JMX_MAX_HANDLES);
		rd_fail(r, msg);
		return -1;
	}
	if (r->nhandles == r->caphandles) {
		int cap = r->caphandles ? r->caphandles * 2 : 64;
		np = realloc(r->handles, (size_t)cap * sizeof(*np));
		if (!np) {
			rd_fail(r, "out of memory");
			return -1;
		}
		r->handles = np;
		r->caphandles = cap;
	}
	r->handles[r->nhandles].is_class = is_class;
	r->handles[r->nhandles].ptr = ptr;
	return r->nhandles++;
}

static jv *parse_return_value(uint8_t *payload, size_t len, rd *r, int allow_void, int *is_void,
	int *is_exception, char *err, size_t errsz);

static jcls *jcls_new(rd *r)
{
	jcls **np;
	jcls *c = calloc(1, sizeof(*c));

	if (!c)
		return NULL;
	if (r->nclasses == r->capclasses) {
		int cap = r->capclasses ? r->capclasses * 2 : 32;
		np = realloc(r->classes, (size_t)cap * sizeof(*np));
		if (!np) {
			free(c);
			return NULL;
		}
		r->classes = np;
		r->capclasses = cap;
	}
	r->classes[r->nclasses++] = c;
	return c;
}

static jv *rd_content(rd *r);
static void rd_free(rd *r);
static jcls *rd_classdesc(rd *r);
static jv *jv_field(jv *obj, const char *name);

static int rd_annotation(rd *r, jv *owner)
{
	for (;;) {
		uint8_t tc;
		if (!rd_need(r, 1))
			return 0;
		tc = *r->p;
		if (tc == TC_ENDBLOCKDATA) {
			r->p++;
			return 1;
		}
		if (tc == TC_BLOCKDATA || tc == TC_BLOCKDATALONG) {
			uint32_t n = 0;
			uint8_t *np;
			r->p++;
			if (tc == TC_BLOCKDATA) {
				uint8_t b;
				if (!rd_u8(r, &b))
					return 0;
				n = b;
			} else if (!rd_u32(r, &n)) {
				return 0;
			}
			if (!rd_need(r, n))
				return 0;
			if (owner) {
				if (owner->ann_len + n > (size_t)JMX_MAX_PACKET) {
					rd_fail(r, "annotation block too large");
					return 0;
				}
				np = realloc(owner->ann, owner->ann_len + n);
				if (!np) {
					rd_fail(r, "out of memory");
					return 0;
				}
				owner->ann = np;
				memcpy(owner->ann + owner->ann_len, r->p, n);
				owner->ann_len += n;
			}
			r->p += n;
			continue;
		}
		{
			jv *child = rd_content(r);
			jv **ne;
			if (!child)
				return 0;
			if (owner) {
				if (owner->nel >= JMX_MAX_ELEMS) {
					char msg[96];
					snprintf(msg, sizeof(msg), "too many annotation objects (limit %d)", JMX_MAX_ELEMS);
					rd_fail(r, msg);
					return 0;
				}
				ne = realloc(owner->el, (size_t)(owner->nel + 1) * sizeof(*ne));
				if (!ne) {
					rd_fail(r, "out of memory");
					return 0;
				}
				owner->el = ne;
				owner->el[owner->nel++] = child;
			}
		}
	}
}

static jcls *rd_classdesc(rd *r)
{
	uint8_t tc;
	jcls *c;
	int i;

	if (!rd_u8(r, &tc))
		return NULL;
	if (tc == TC_NULL)
		return NULL;
	if (tc == TC_REFERENCE) {
		uint32_t h;
		int idx;
		if (!rd_u32(r, &h))
			return NULL;
		idx = (int)h - BASE_HANDLE;
		if (idx < 0 || idx >= r->nhandles || !r->handles[idx].is_class || !r->handles[idx].ptr) {
			rd_fail(r, "bad class descriptor reference");
			return NULL;
		}
		return r->handles[idx].ptr;
	}
	if (tc == TC_PROXYCLASSDESC) {
		uint32_t ni, i;
		int saw_jmx = 0;

		/* Java 8 exports JMX stubs as dynamic proxies. Read the descriptor only. */
		c = jcls_new(r);
		if (!c) {
			rd_fail(r, "out of memory");
			return NULL;
		}
		c->proxy = 1;
		c->name = strdup("$Proxy");
		if (!c->name) {
			rd_fail(r, "out of memory");
			return NULL;
		}
		if (rd_handle(r, c, 1) < 0)
			return NULL;
		if (!rd_u32(r, &ni) || ni == 0 || ni > 8) {
			rd_fail(r, "unsupported RMI proxy");
			return NULL;
		}
		for (i = 0; i < ni; i++) {
			char *iface = rd_utf(r);
			if (!iface)
				return NULL;
			if (!strcmp(iface, "javax.management.remote.rmi.RMIServer") ||
			    !strcmp(iface, "javax.management.remote.rmi.RMIConnection"))
				saw_jmx = 1;
			else if (strcmp(iface, "java.rmi.Remote")) {
				free(iface);
				rd_fail(r, "unsupported RMI proxy interface");
				return NULL;
			}
			free(iface);
		}
		if (!saw_jmx) {
			rd_fail(r, "unsupported RMI proxy interface");
			return NULL;
		}
		if (!rd_annotation(r, NULL))
			return NULL;
		c->super = rd_classdesc(r);
		if (r->err[0])
			return NULL;
		if (!c->super || !c->super->name || strcmp(c->super->name, "java.lang.reflect.Proxy")) {
			rd_fail(r, "unsupported RMI proxy superclass");
			return NULL;
		}
		return c;
	}
	if (tc != TC_CLASSDESC) {
		rd_fail(r, "expected class descriptor");
		return NULL;
	}
	c = jcls_new(r);
	if (!c) {
		rd_fail(r, "out of memory");
		return NULL;
	}
	c->name = rd_utf(r);
	if (!c->name || !rd_u64(r, (uint64_t *)&c->uid))
		return NULL;
	if (rd_handle(r, c, 1) < 0)
		return NULL;
	if (!rd_u8(r, &c->flags))
		return NULL;
	{
		uint16_t nf;
		if (!rd_u16(r, &nf))
			return NULL;
		if (nf > JMX_MAX_FIELDS) {
			rd_fail(r, "too many serial fields");
			return NULL;
		}
		c->nfields = nf;
		if (nf) {
			c->fields = calloc(nf, sizeof(*c->fields));
			if (!c->fields) {
				rd_fail(r, "out of memory");
				return NULL;
			}
		}
		for (i = 0; i < nf; i++) {
			uint8_t t;
			if (!rd_u8(r, &t))
				return NULL;
			c->fields[i].type = (char)t;
			c->fields[i].name = rd_utf(r);
			if (!c->fields[i].name)
				return NULL;
			if (t == '[' || t == 'L') {
				jv *cn = rd_content(r);
				if (!cn || cn->kind != JV_STR) {
					rd_fail(r, "bad field class name");
					return NULL;
				}
				c->fields[i].cls = cn->s;
			}
		}
	}
	if (!rd_annotation(r, NULL))
		return NULL;
	c->super = rd_classdesc(r);
	if (r->err[0])
		return NULL;
	return c;
}

static int class_named(jcls *c, const char *name)
{
	for (; c; c = c->super) {
		if (c->name && !strcmp(c->name, name))
			return 1;
	}
	return 0;
}

static int ann_u16(const uint8_t *p, size_t n, size_t *off, uint16_t *v)
{
	if (*off + 2 > n)
		return 0;
	*v = (uint16_t)((p[*off] << 8) | p[*off + 1]);
	*off += 2;
	return 1;
}

static int parse_stub_ann(jv *v)
{
	const uint8_t *p = v->ann;
	size_t n = v->ann_len;
	size_t off = 0;
	uint16_t sl;
	char *ref;
	uint8_t format = 0;

	if (!p || n < 4)
		return 0;
	if (!ann_u16(p, n, &off, &sl) || off + sl > n)
		return 0;
	ref = mutf_decode(p + off, sl);
	off += sl;
	if (!ref)
		return 0;
	if (!strcmp(ref, "UnicastRef2")) {
		if (off >= n) {
			free(ref);
			return 0;
		}
		format = p[off++];
		if (format != 0 && format != 1) {
			free(ref);
			return 0;
		}
	} else if (strcmp(ref, "UnicastRef")) {
		free(ref);
		return 0;
	}
	free(ref);
	if (!ann_u16(p, n, &off, &sl) || off + sl > n)
		return 0;
	{
		char *host = mutf_decode(p + off, sl);
		off += sl;
		if (!host)
			return 0;
		strlcpy(v->host, host, sizeof(v->host));
		free(host);
	}
	if (off + 4 > n)
		return 0;
	v->port = (int)(((uint32_t)p[off] << 24) | ((uint32_t)p[off + 1] << 16) | ((uint32_t)p[off + 2] << 8) | p[off + 3]);
	off += 4;
	if (format == 1) {
		jv *fac;

		/* JDK 21 writes UnicastRef2 format 1 as a block (type, host, port),
		 * then the client socket factory object, then an ObjID block.
		 * rd_annotation stores those blocks in ann and the factory in el. */
		if (v->nel != 1 || !v->el || !v->el[0])
			return 0;
		fac = v->el[0];
		if (fac->kind != JV_NULL) {
			if (!fac->cls || strcmp(fac->cls, "javax.rmi.ssl.SslRMIClientSocketFactory"))
				return 0;
			v->ssl = 1;
		}
	}
	if (off + 22 + 1 > n)
		return 0;
	memcpy(v->objid, p + off, 22);
	v->objid_len = 22;
	v->kind = JV_STUB;
	return 1;
}

static int rd_fields(rd *r, jv *obj, jcls *c)
{
	int i;

	if (!c)
		return 1;
	if (!rd_fields(r, obj, c->super))
		return 0;
	if ((c->flags & SC_SERIALIZABLE) && !(c->flags & SC_EXTERNALIZABLE)) {
		for (i = 0; i < c->nfields; i++) {
			char t = c->fields[i].type;
			jv *val = NULL;
			if (obj->nf >= JMX_MAX_FIELDS * 4) {
				rd_fail(r, "too many object fields");
				return 0;
			}
			if (t == 'B' || t == 'C' || t == 'I' || t == 'S' || t == 'Z' || t == 'J') {
				val = jv_new(r, t == 'Z' ? JV_BOOL : JV_I64);
				if (!val)
					return 0;
				if (t == 'J') {
					uint64_t x;
					if (!rd_u64(r, &x))
						return 0;
					val->i = (int64_t)x;
				} else if (t == 'I') {
					uint32_t x;
					if (!rd_u32(r, &x))
						return 0;
					val->i = (int32_t)x;
				} else if (t == 'S' || t == 'C') {
					uint16_t x;
					if (!rd_u16(r, &x))
						return 0;
					val->i = (t == 'S') ? (int16_t)x : x;
				} else {
					uint8_t x;
					if (!rd_u8(r, &x))
						return 0;
					val->i = (t == 'B') ? (int8_t)x : x;
					if (t == 'Z')
						val->b = x ? 1 : 0;
				}
			} else if (t == 'F' || t == 'D') {
				val = jv_new(r, JV_F64);
				if (!val)
					return 0;
				if (t == 'F') {
					uint32_t x;
					union { uint32_t u; float f; } u;
					if (!rd_u32(r, &x))
						return 0;
					u.u = x;
					val->f = u.f;
				} else {
					uint64_t x;
					union { uint64_t u; double d; } u;
					if (!rd_u64(r, &x))
						return 0;
					u.u = x;
					val->f = u.d;
				}
			} else if (t == 'L' || t == '[') {
				val = rd_content(r);
				if (!val)
					return 0;
			} else {
				rd_fail(r, "unknown field type");
				return 0;
			}
			{
				char **nfn = realloc(obj->fn, (size_t)(obj->nf + 1) * sizeof(*nfn));
				jv **nfv = realloc(obj->fv, (size_t)(obj->nf + 1) * sizeof(*nfv));
				if (!nfn || !nfv) {
					free(nfn);
					free(nfv);
					rd_fail(r, "out of memory");
					return 0;
				}
				obj->fn = nfn;
				obj->fv = nfv;
				obj->fn[obj->nf] = c->fields[i].name;
				obj->fv[obj->nf] = val;
				obj->nf++;
			}
		}
	}
	if ((c->flags & SC_WRITE_METHOD) || (c->flags & SC_EXTERNALIZABLE)) {
		if (c->flags & SC_EXTERNALIZABLE && !(c->flags & SC_BLOCK_DATA)) {
			rd_fail(r, "externalizable protocol 1 is not supported");
			return 0;
		}
		if (!rd_annotation(r, obj))
			return 0;
	}
	return 1;
}

static jv *rd_new_object(rd *r, jcls *c)
{
	jv *obj = jv_new(r, JV_OBJ);

	if (!obj || !c || !c->name)
		return NULL;
	obj->cls = strdup(c->name);
	if (!obj->cls) {
		rd_fail(r, "out of memory");
		return NULL;
	}
	if (rd_handle(r, obj, 0) < 0)
		return NULL;
	if (!rd_fields(r, obj, c))
		return NULL;
	if (class_named(c, "java.rmi.server.RemoteObject") && obj->ann_len >= 12) {
		uint16_t sl = (uint16_t)((obj->ann[0] << 8) | obj->ann[1]);
		if ((size_t)sl + 2 <= obj->ann_len && sl >= 10 && !memcmp(obj->ann + 2, "UnicastRef", 10) &&
		    !parse_stub_ann(obj)) {
			rd_fail(r, "unsupported or malformed RMI stub");
			return NULL;
		}
	}
	if (c->proxy) {
		jv *handler = jv_field(obj, "h");
		if (!handler || handler->kind != JV_STUB || !handler->cls ||
		    strcmp(handler->cls, "java.rmi.server.RemoteObjectInvocationHandler")) {
			rd_fail(r, "jmx proxy handler is not an RMI stub");
			return NULL;
		}
		strlcpy(obj->host, handler->host, sizeof(obj->host));
		obj->port = handler->port;
		obj->ssl = handler->ssl;
		memcpy(obj->objid, handler->objid, handler->objid_len);
		obj->objid_len = handler->objid_len;
		obj->kind = JV_STUB;
	}
	return obj;
}

static jv *rd_content(rd *r)
{
	uint8_t tc;
	jv *v;

	if (r->depth >= JMX_MAX_DEPTH) {
		rd_fail(r, "serialization nesting too deep");
		return NULL;
	}
	r->depth++;
	if (!rd_u8(r, &tc)) {
		r->depth--;
		return NULL;
	}
	if (tc == TC_RESET) {
		r->nhandles = 0;
		r->depth--;
		return rd_content(r);
	}
	if (tc == TC_NULL) {
		v = jv_new(r, JV_NULL);
		r->depth--;
		return v;
	}
	if (tc == TC_REFERENCE) {
		uint32_t h;
		int idx;
		if (!rd_u32(r, &h)) {
			r->depth--;
			return NULL;
		}
		idx = (int)h - BASE_HANDLE;
		if (idx < 0 || idx >= r->nhandles || r->handles[idx].is_class || !r->handles[idx].ptr) {
			rd_fail(r, "bad object reference");
			r->depth--;
			return NULL;
		}
		r->depth--;
		return r->handles[idx].ptr;
	}
	if (tc == TC_STRING || tc == TC_LONGSTRING) {
		uint64_t n = 0;
		if (tc == TC_STRING) {
			uint16_t s;
			if (!rd_u16(r, &s)) {
				r->depth--;
				return NULL;
			}
			n = s;
		} else if (!rd_u64(r, &n) || n > (uint64_t)JMX_MAX_PACKET) {
			rd_fail(r, "long string too large");
			r->depth--;
			return NULL;
		}
		if (!rd_need(r, (size_t)n)) {
			r->depth--;
			return NULL;
		}
		v = jv_new(r, JV_STR);
		if (!v) {
			r->depth--;
			return NULL;
		}
		v->s = mutf_decode(r->p, (size_t)n);
		r->p += n;
		if (!v->s || rd_handle(r, v, 0) < 0) {
			rd_fail(r, "invalid string");
			r->depth--;
			return NULL;
		}
		r->depth--;
		return v;
	}
	if (tc == TC_CLASS) {
		jcls *c = rd_classdesc(r);
		v = jv_new(r, JV_STR);
		if (!c || !v) {
			r->depth--;
			return NULL;
		}
		v->s = strdup(c->name ? c->name : "");
		if (!v->s || rd_handle(r, v, 0) < 0) {
			r->depth--;
			return NULL;
		}
		r->depth--;
		return v;
	}
	if (tc == TC_OBJECT) {
		jcls *c = rd_classdesc(r);
		if (!c) {
			r->depth--;
			return NULL;
		}
		v = rd_new_object(r, c);
		r->depth--;
		return v;
	}
	if (tc == TC_ENUM) {
		jcls *c = rd_classdesc(r);
		jv *name;
		if (!c) {
			r->depth--;
			return NULL;
		}
		v = jv_new(r, JV_STR);
		if (!v || rd_handle(r, v, 0) < 0) {
			r->depth--;
			return NULL;
		}
		name = rd_content(r);
		if (!name || name->kind != JV_STR) {
			rd_fail(r, "bad enum constant");
			r->depth--;
			return NULL;
		}
		v->s = strdup(name->s);
		v->cls = strdup(c->name ? c->name : "");
		r->depth--;
		return v;
	}
	if (tc == TC_ARRAY) {
		jcls *c = rd_classdesc(r);
		uint32_t n, i;
		if (!c || !c->name || c->name[0] != '[') {
			rd_fail(r, "bad array class");
			r->depth--;
			return NULL;
		}
		if (!rd_u32(r, &n) || n > JMX_MAX_ELEMS) {
			char msg[96];
			snprintf(msg, sizeof(msg), "array too large (limit %d)", JMX_MAX_ELEMS);
			rd_fail(r, msg);
			r->depth--;
			return NULL;
		}
		v = jv_new(r, JV_ARR);
		if (!v || rd_handle(r, v, 0) < 0) {
			r->depth--;
			return NULL;
		}
		v->cls = strdup(c->name);
		v->nel = (int)n;
		if (n) {
			v->el = calloc(n, sizeof(*v->el));
			if (!v->el) {
				rd_fail(r, "out of memory");
				r->depth--;
				return NULL;
			}
		}
		if (c->name[1] == 'L' || c->name[1] == '[') {
			for (i = 0; i < n; i++) {
				v->el[i] = rd_content(r);
				if (!v->el[i]) {
					r->depth--;
					return NULL;
				}
			}
		} else {
			for (i = 0; i < n; i++) {
				jv *item = jv_new(r, JV_I64);
				if (!item) {
					r->depth--;
					return NULL;
				}
				if (c->name[1] == 'J') {
					uint64_t x;
					if (!rd_u64(r, &x)) {
						r->depth--;
						return NULL;
					}
					item->i = (int64_t)x;
				} else if (c->name[1] == 'I') {
					uint32_t x;
					if (!rd_u32(r, &x)) {
						r->depth--;
						return NULL;
					}
					item->i = (int32_t)x;
				} else if (c->name[1] == 'B' || c->name[1] == 'Z') {
					uint8_t x;
					if (!rd_u8(r, &x)) {
						r->depth--;
						return NULL;
					}
					item->i = (c->name[1] == 'B') ? (int8_t)x : x;
					item->kind = c->name[1] == 'Z' ? JV_BOOL : JV_I64;
					item->b = x ? 1 : 0;
				} else if (c->name[1] == 'S' || c->name[1] == 'C') {
					uint16_t x;
					if (!rd_u16(r, &x)) {
						r->depth--;
						return NULL;
					}
					item->i = x;
				} else if (c->name[1] == 'D' || c->name[1] == 'F') {
					item->kind = JV_F64;
					if (c->name[1] == 'F') {
						uint32_t x;
						union { uint32_t u; float f; } u;
						if (!rd_u32(r, &x)) {
							r->depth--;
							return NULL;
						}
						u.u = x;
						item->f = u.f;
					} else {
						uint64_t x;
						union { uint64_t u; double d; } u;
						if (!rd_u64(r, &x)) {
							r->depth--;
							return NULL;
						}
						u.u = x;
						item->f = u.d;
					}
				} else {
					rd_fail(r, "unsupported primitive array");
					r->depth--;
					return NULL;
				}
				v->el[i] = item;
			}
		}
		r->depth--;
		return v;
	}
	rd_fail(r, "unsupported serialization token");
	r->depth--;
	return NULL;
}

static void rd_free(rd *r)
{
	int i, j;

	for (i = 0; i < r->nowned; i++) {
		jv *v = r->owned[i];
		if (!v)
			continue;
		free(v->cls);
		free(v->s);
		free(v->fn);
		free(v->fv);
		free(v->el);
		free(v->ann);
		free(v);
	}
	for (i = 0; i < r->nclasses; i++) {
		jcls *c = r->classes[i];
		if (!c)
			continue;
		free(c->name);
		for (j = 0; j < c->nfields; j++)
			free(c->fields[j].name);
		free(c->fields);
		free(c);
	}
	free(r->owned);
	free(r->handles);
	free(r->classes);
}

static jv *jv_field(jv *obj, const char *name)
{
	int i;

	if (!obj || obj->kind != JV_OBJ)
		return NULL;
	for (i = 0; i < obj->nf; i++) {
		if (obj->fn[i] && !strcmp(obj->fn[i], name))
			return obj->fv[i];
	}
	return NULL;
}

static const char *jv_string(jv *v)
{
	if (!v)
		return NULL;
	if (v->kind == JV_STR)
		return v->s;
	if (v->kind == JV_OBJ) {
		jv *n = jv_field(v, "value");
		/* ObjectName new form stores the name in the annotation, not a field. */
		if (v->cls && !strcmp(v->cls, "javax.management.ObjectName") && v->nel > 0 && v->el[0] &&
		    v->el[0]->kind == JV_STR)
			return v->el[0]->s;
		if (n && n->kind == JV_STR)
			return n->s;
		n = jv_field(v, "canonicalName");
		if (n && n->kind == JV_STR)
			return n->s;
	}
	return NULL;
}


static int parse_return_header(uint8_t *payload, size_t len, rd *r, uint8_t *code, char *err, size_t errsz)
{
	memset(r, 0, sizeof(*r));
	r->p = payload;
	r->end = payload + len;
	if (!rd_need(r, 4) || r->p[0] != 0xac || r->p[1] != 0xed || r->p[2] != 0x00 || r->p[3] != 0x05) {
		seterr(err, errsz, len < 4 ? "jmx return header truncated" : "jmx return is not a java serialization stream");
		return 0;
	}
	r->p += 4;
	{
		/* Normal/exceptional code plus the DGC UID, written by ObjectOutputStream. */
		uint8_t hdr[15];
		if (!rd_block_bytes(r, hdr, sizeof(hdr))) {
			seterr(err, errsz, r->err[0] ? r->err : "jmx return header truncated");
			return 0;
		}
		*code = hdr[0];
	}
	return 1;
}

static jv *parse_return_exception(rd *r, char *err, size_t errsz)
{
	jv *ex = rd_content(r);
	const char *msg = NULL;

	if (!ex) {
		seterr(err, errsz, r->err[0] ? r->err : "jmx remote exception");
		return NULL;
	}
	{
		jv *dm = jv_field(ex, "detailMessage");
		if (dm && dm->kind == JV_STR)
			msg = dm->s;
		else if (ex->cls)
			msg = ex->cls;
	}
	seterr(err, errsz, msg ? msg : "jmx remote exception");
	return NULL;
}

/* allow_void: RMIConnection.close returns no value after the normal header. */
static jv *parse_return_value(uint8_t *payload, size_t len, rd *r, int allow_void, int *is_void,
	int *is_exception, char *err, size_t errsz)
{
	uint8_t code = 0;

	if (is_void)
		*is_void = 0;
	if (is_exception)
		*is_exception = 0;
	if (!parse_return_header(payload, len, r, &code, err, errsz))
		return NULL;
	if (code == 0x02) {
		if (is_exception)
			*is_exception = 1;
		return parse_return_exception(r, err, errsz);
	}
	if (code != 0x01) {
		seterr(err, errsz, "jmx unknown return code");
		return NULL;
	}
	if (allow_void && r->p == r->end) {
		if (is_void)
			*is_void = 1;
		return NULL;
	}
	{
		jv *val = rd_content(r);
		if (!val) {
			seterr(err, errsz, r->err[0] ? r->err : "jmx return parse failed");
			return NULL;
		}
		return val;
	}
}

static int emit_number(jmx_sample_fn cb, void *arg, const char *object, const char *attr, const char *item, jv *v,
	int *samples, const jmx_sample_label *extra, int nextra)
{
	if (!v || *samples >= JMX_MAX_SAMPLES)
		return 0;
	if (v->kind == JV_OBJ && v->cls) {
		jv *val = jv_field(v, "value");
		if (val)
			return emit_number(cb, arg, object, attr, item, val, samples, extra, nextra);
	}
	if (v->kind == JV_I64) {
		cb(arg, object, attr, item, 1, v->i, (double)v->i, NULL, extra, nextra);
		(*samples)++;
		return 1;
	}
	if (v->kind == JV_BOOL) {
		cb(arg, object, attr, item, 1, v->b, v->b, NULL, extra, nextra);
		(*samples)++;
		return 1;
	}
	if (v->kind == JV_F64) {
		cb(arg, object, attr, item, 0, (int64_t)v->f, v->f, NULL, extra, nextra);
		(*samples)++;
		return 1;
	}
	return 0;
}

static void item_join(char *dst, size_t dstlen, const char *prefix, const char *key)
{
	if (!dst || !dstlen)
		return;
	if (prefix && prefix[0] && key && key[0])
		snprintf(dst, dstlen, "%s.%s", prefix, key);
	else if (key && key[0])
		strlcpy(dst, key, dstlen);
	else if (prefix)
		strlcpy(dst, prefix, dstlen);
	else
		dst[0] = 0;
}

static int64_t date_millis(jv *v)
{
	const uint8_t *p;
	uint64_t u = 0;
	int i;

	if (!v || !v->ann || v->ann_len < 8)
		return 0;
	p = v->ann;
	for (i = 0; i < 8; i++)
		u = (u << 8) | p[i];
	return (int64_t)u;
}

static void emit_flat(jmx_sample_fn cb, void *arg, const char *object, const char *attr,
	const char *item, jv *v, int depth, int *samples, int exporter,
	const jmx_sample_label *extra, int nextra);

static jv *map_body(jv *map, int depth)
{
	jv *inner;

	if (!map || depth > JMX_MAX_FLATTEN)
		return NULL;
	if (map->kind != JV_OBJ)
		return map;
	if (map->nel > 0)
		return map;
	inner = jv_field(map, "m");
	if (inner)
		return map_body(inner, depth + 1);
	inner = jv_field(map, "map");
	if (inner)
		return map_body(inner, depth + 1);
	return map;
}

static jv *list_body(jv *key, int depth)
{
	jv *inner;

	if (!key || depth > 4)
		return key;
	if (key->kind == JV_ARR)
		return key;
	if (key->kind != JV_OBJ)
		return key;
	if (key->nel > 0)
		return key;
	inner = jv_field(key, "a");
	if (!inner)
		inner = jv_field(key, "list");
	if (!inner)
		inner = jv_field(key, "c");
	if (inner && inner != key)
		return list_body(inner, depth + 1);
	return key;
}

static void map_key(jv *key, char *dst, size_t dstlen)
{
	int i;
	size_t used = 0;

	if (!dst || !dstlen)
		return;
	dst[0] = 0;
	if (!key)
		return;
	key = list_body(key, 0);
	if (jv_string(key)) {
		strlcpy(dst, jv_string(key), dstlen);
		return;
	}
	if (key->kind == JV_ARR || (key->kind == JV_OBJ && key->nel > 0)) {
		for (i = 0; i < key->nel; i++) {
			const char *part = jv_string(key->el[i]);
			char num[32];
			if (!part && key->el[i] && (key->el[i]->kind == JV_I64 || key->el[i]->kind == JV_BOOL)) {
				snprintf(num, sizeof(num), "%lld", (long long)key->el[i]->i);
				part = num;
			}
			if (!part)
				part = "?";
			if (used && used + 1 < dstlen)
				dst[used++] = ',';
			if (used < dstlen - 1) {
				strlcpy(dst + used, part, dstlen - used);
				used = strlen(dst);
			}
		}
	}
}

static void emit_skip(jmx_sample_fn cb, void *arg, const char *object, const char *attr,
	const char *item, const char *why, const jmx_sample_label *extra, int nextra)
{
	if (cb)
		cb(arg, object, attr, item, -1, 0, 0, why ? why : "unsupported", extra, nextra);
}

static void emit_map_pairs(jmx_sample_fn cb, void *arg, const char *object, const char *attr,
	const char *item, jv *map, int depth, int *samples, int exporter,
	const jmx_sample_label *extra, int nextra)
{
	int i;
	jv *body = map_body(map, 0);

	if (!body || body->nel <= 0)
		return;
	if (body->nel % 2) {
		emit_skip(cb, arg, object, attr, item, "map entry count is odd", extra, nextra);
		return;
	}
	for (i = 0; i + 1 < body->nel && *samples < JMX_MAX_SAMPLES; i += 2) {
		char key[256];
		char next[256];
		map_key(body->el[i], key, sizeof(key));
		item_join(next, sizeof(next), item, key[0] ? key : "row");
		emit_flat(cb, arg, object, attr, next, body->el[i + 1], depth + 1, samples, exporter, extra, nextra);
	}
}

static jv *composite_contents(jv *comp)
{
	jv *contents;

	if (!comp || comp->kind != JV_OBJ)
		return NULL;
	contents = jv_field(comp, "contents");
	return contents ? map_body(contents, 0) : NULL;
}

static jv *composite_get(jv *comp, const char *key)
{
	jv *body = composite_contents(comp);
	int i;

	if (!body || !key || body->nel < 2)
		return NULL;
	for (i = 0; i + 1 < body->nel; i += 2) {
		const char *k = jv_string(body->el[i]);
		if (k && !strcmp(k, key))
			return body->el[i + 1];
	}
	return NULL;
}

static void label_text(jv *v, char *dst, size_t dstlen)
{
	const char *s;

	if (!dst || !dstlen)
		return;
	dst[0] = 0;
	if (!v)
		return;
	s = jv_string(v);
	if (s) {
		strlcpy(dst, s, dstlen);
		return;
	}
	if (v->kind == JV_OBJ && v->cls) {
		jv *val = jv_field(v, "value");
		if (val && val != v) {
			label_text(val, dst, dstlen);
			return;
		}
	}
	if (v->kind == JV_I64 || v->kind == JV_BOOL)
		snprintf(dst, dstlen, "%lld", (long long)(v->kind == JV_BOOL ? v->b : v->i));
	else if (v->kind == JV_F64)
		snprintf(dst, dstlen, "%.17g", v->f);
}

static int extra_push(jmx_sample_label *dst, int n, const char *name, const char *value)
{
	if (!dst || n < 0 || n >= JMX_SAMPLE_LABELS || !name || !name[0])
		return n;
	strlcpy(dst[n].name, name, sizeof(dst[n].name));
	strlcpy(dst[n].value, value ? value : "", sizeof(dst[n].value));
	return n + 1;
}

static int index_name_match(jv *names, const char *key)
{
	jv *body = list_body(names, 0);
	int i;

	if (!body || !key)
		return 0;
	for (i = 0; i < body->nel; i++) {
		const char *nm = jv_string(body->el[i]);
		if (nm && !strcmp(nm, key))
			return 1;
	}
	return 0;
}

static int tabular_row_labels(jv *table, jv *row, jv *row_key, jmx_sample_label *dst, int n)
{
	jv *type = jv_field(table, "tabularType");
	jv *names;
	jv *keys;
	int i;

	if (!type)
		return -1;
	names = jv_field(type, "indexNames");
	names = list_body(names, 0);
	if (!names || names->nel <= 0)
		return -1;
	keys = list_body(row_key, 0);
	for (i = 0; i < names->nel; i++) {
		const char *idx = jv_string(names->el[i]);
		jv *val = NULL;
		if (!idx || !idx[0])
			continue;
		if (keys && i < keys->nel)
			val = keys->el[i];
		if (!val)
			val = composite_get(row, idx);
		if (val && val->kind == JV_OBJ && val->cls && strstr(val->cls, "CompositeData")) {
			jv *body = composite_contents(val);
			int k;
			if (!body)
				continue;
			for (k = 0; k + 1 < body->nel; k += 2) {
				char lname[128];
				char lval[256];
				const char *sub = jv_string(body->el[k]);
				if (!sub)
					continue;
				snprintf(lname, sizeof(lname), "%s_%s", idx, sub);
				label_text(body->el[k + 1], lval, sizeof(lval));
				n = extra_push(dst, n, lname, lval);
			}
		} else {
			char lval[256];
			label_text(val, lval, sizeof(lval));
			n = extra_push(dst, n, idx, lval);
		}
	}
	return n;
}

static void emit_exporter_table(jmx_sample_fn cb, void *arg, const char *object, const char *attr,
	const char *item, jv *table, int depth, int *samples, const jmx_sample_label *extra, int nextra)
{
	jv *map = jv_field(table, "dataMap");
	jv *body;
	jv *type = jv_field(table, "tabularType");
	jv *indexes = type ? list_body(jv_field(type, "indexNames"), 0) : NULL;
	int i;

	if (!map)
		map = jv_field(table, "map");
	body = map_body(map, 0);
	if (!body || !indexes || indexes->nel <= 0 || body->nel < 2 || (body->nel % 2)) {
		emit_map_pairs(cb, arg, object, attr, item, map, depth, samples, 1, extra, nextra);
		return;
	}
	for (i = 0; i + 1 < body->nel && *samples < JMX_MAX_SAMPLES; i += 2) {
		jv *row = body->el[i + 1];
		jv *contents = composite_contents(row);
		jmx_sample_label labs[JMX_SAMPLE_LABELS];
		int nlab = 0;
		int k;
		int added;

		if (extra && nextra > 0) {
			if (nextra > JMX_SAMPLE_LABELS)
				nextra = JMX_SAMPLE_LABELS;
			memcpy(labs, extra, (size_t)nextra * sizeof(*labs));
			nlab = nextra;
		}
		added = tabular_row_labels(table, row, body->el[i], labs, nlab);
		if (added < 0 || !contents)
			continue;
		nlab = added;
		for (k = 0; k + 1 < contents->nel && *samples < JMX_MAX_SAMPLES; k += 2) {
			const char *vk = jv_string(contents->el[k]);
			char next[256];
			if (!vk || index_name_match(indexes, vk))
				continue;
			if (!strcasecmp(vk, "value"))
				strlcpy(next, item ? item : "", sizeof(next));
			else
				item_join(next, sizeof(next), item, vk);
			emit_flat(cb, arg, object, attr, next, contents->el[k + 1], depth + 1, samples, 1, labs, nlab);
		}
	}
}

static int date_class(const char *cls)
{
	return cls && (!strcmp(cls, "java.util.Date") || !strcmp(cls, "java.sql.Date") ||
		!strcmp(cls, "java.sql.Time") || !strcmp(cls, "java.sql.Timestamp"));
}

static void emit_flat(jmx_sample_fn cb, void *arg, const char *object, const char *attr,
	const char *item, jv *v, int depth, int *samples, int exporter,
	const jmx_sample_label *extra, int nextra)
{
	int i;

	if (!cb || !v || v->kind == JV_NULL || !samples || *samples >= JMX_MAX_SAMPLES)
		return;
	if (depth > JMX_MAX_FLATTEN) {
		emit_skip(cb, arg, object, attr, item, "jmx value nesting too deep", extra, nextra);
		return;
	}
	if (v->kind == JV_STR && v->cls && v->cls[0]) {
		cb(arg, object, attr, item, 1, 1, 1.0, v->s ? v->s : "", extra, nextra);
		(*samples)++;
		return;
	}
	if (v->kind == JV_OBJ && date_class(v->cls)) {
		int64_t ms = date_millis(v);
		cb(arg, object, attr, item, 1, ms, (double)ms, NULL, extra, nextra);
		(*samples)++;
		return;
	}
	if (emit_number(cb, arg, object, attr, item, v, samples, extra, nextra))
		return;
	if (v->kind == JV_STR) {
		emit_skip(cb, arg, object, attr, item, "string attribute", extra, nextra);
		return;
	}
	if (v->kind == JV_ARR) {
		for (i = 0; i < v->nel && *samples < JMX_MAX_SAMPLES; i++) {
			char idx[32];
			char next[256];
			snprintf(idx, sizeof(idx), "%d", i);
			item_join(next, sizeof(next), item, idx);
			emit_flat(cb, arg, object, attr, next, v->el[i], depth + 1, samples, exporter, extra, nextra);
		}
		return;
	}
	if (v->kind == JV_OBJ && v->cls && strstr(v->cls, "CompositeData")) {
		jv *contents = jv_field(v, "contents");
		if (!contents)
			emit_skip(cb, arg, object, attr, item, "CompositeData has no contents", extra, nextra);
		else
			emit_map_pairs(cb, arg, object, attr, item, contents, depth, samples, exporter, extra, nextra);
		return;
	}
	if (v->kind == JV_OBJ && v->cls && strstr(v->cls, "TabularData")) {
		jv *map = jv_field(v, "dataMap");
		if (!map)
			map = jv_field(v, "map");
		if (!map)
			emit_skip(cb, arg, object, attr, item, "TabularData has no dataMap", extra, nextra);
		else if (exporter)
			emit_exporter_table(cb, arg, object, attr, item, v, depth, samples, extra, nextra);
		else
			emit_map_pairs(cb, arg, object, attr, item, map, depth, samples, exporter, extra, nextra);
		return;
	}
	emit_skip(cb, arg, object, attr, item, v->cls ? v->cls : "unsupported value", extra, nextra);
}

static void emit_value(jmx_sample_fn cb, void *arg, const char *object, const char *attr, jv *v, int *samples,
	int exporter)
{
	emit_flat(cb, arg, object, attr, NULL, v, 0, samples, exporter, NULL, 0);
}

static int collect_names(jv *set, char ***names, int *count)
{
	int i;
	char **out;
	int n = 0;
	int cap;
	jv *inner;
	jv *elements;

	if (!set)
		return 0;
	if (set->kind == JV_OBJ) {
		inner = jv_field(set, "c");
		if (inner && set->cls && strstr(set->cls, "Unmodifiable"))
			return collect_names(inner, names, count);
		elements = jv_field(set, "elements");
		if (elements && elements->kind == JV_ARR)
			return collect_names(elements, names, count);
		inner = jv_field(set, "e0");
		if (inner) {
			jv *pair[2];
			int pn = 0;
			pair[pn++] = inner;
			inner = jv_field(set, "e1");
			if (inner)
				pair[pn++] = inner;
			out = calloc((size_t)pn, sizeof(*out));
			if (!out)
				return 0;
			for (i = 0; i < pn; i++) {
				const char *nm = jv_string(pair[i]);
				if (!nm)
					continue;
				out[n] = strdup(nm);
				if (!out[n])
					break;
				n++;
			}
			*names = out;
			*count = n;
			return 1;
		}
	}
	cap = set->nel > 0 ? set->nel : 1;
	if (cap > JMX_MAX_ELEMS)
		cap = JMX_MAX_ELEMS;
	out = calloc((size_t)cap, sizeof(*out));
	if (!out)
		return 0;
	if (set->kind == JV_OBJ || set->kind == JV_ARR) {
		for (i = 0; i < set->nel && n < cap; i++) {
			const char *nm = jv_string(set->el[i]);
			if (!nm)
				continue;
			out[n] = strdup(nm);
			if (!out[n])
				break;
			n++;
		}
	}
	*names = out;
	*count = n;
	return 1;
}

static int readable_attrs(jv *info, const char *object, const jmx_target_cfg *cfg, char ***names, int *count,
	int *truncated)
{
	jv *attrs = jv_field(info, "attributes");
	char **out;
	int n = 0, i;

	if (truncated)
		*truncated = 0;
	if (!attrs || attrs->kind != JV_ARR)
		return 0;
	out = calloc((size_t)JMX_MAX_ATTRS, sizeof(*out));
	if (!out)
		return 0;
	for (i = 0; i < attrs->nel; i++) {
		jv *a = attrs->el[i];
		jv *readable = jv_field(a, "isRead");
		jv *nm = jv_field(a, "name");
		int ok = 1;
		if (readable) {
			if (readable->kind == JV_BOOL)
				ok = readable->b;
			else if (readable->kind == JV_I64)
				ok = readable->i != 0;
		}
		if (!ok || !nm || nm->kind != JV_STR)
			continue;
		if (!jmx_attr_allowed(cfg, object, nm->s))
			continue;
		if (n >= JMX_MAX_ATTRS) {
			if (truncated)
				*truncated = 1;
			break;
		}
		out[n] = strdup(nm->s);
		if (!out[n])
			break;
		n++;
	}
	*names = out;
	*count = n;
	return 1;
}

static void free_names(char **names, int n)
{
	int i;
	if (!names)
		return;
	for (i = 0; i < n; i++)
		free(names[i]);
	free(names);
}

enum {
	JMX_WAIT_HANDSHAKE = 1,
	JMX_WAIT_RETURN = 2
};

enum {
	JMX_PHASE_LOOKUP = 1,
	JMX_PHASE_NEWCLIENT,
	JMX_PHASE_QUERY,
	JMX_PHASE_INFO,
	JMX_PHASE_ATTRS,
	JMX_PHASE_ATTR1,
	JMX_PHASE_CLOSE
};

typedef struct {
	char host[256];
	int port;
	int ssl;
	uint8_t objid[22];
} jmx_stub_copy;

struct jmx_session {
	char reg_host[256];
	int reg_port;
	int reg_tls;
	char bind_name[128];
	char object_glob[256];
	char hop_host[256];
	int hop_port;
	int hop_tls;
	int hop_retry;
	int active;
	int reconnect;
	int wait;
	int phase;
	int connector_tls;
	int attr_i;
	int fallback;
	const jmx_target_cfg *cfg;
	char user[256];
	char pass[256];
	jmx_stub_copy server;
	jmx_stub_copy conn;
	char **names;
	int nnames;
	int name_i;
	char **attrs;
	int nattrs;
	int mbeans;
	int samples;
	int names_truncated;
	int attrs_truncated;
	char err[256];
};

static void registry_objid(uint8_t out[22])
{
	memset(out, 0, 22);
}

int jmx_handshake_message(uint8_t *out, size_t outlen)
{
	if (!out || outlen < 7)
		return 0;
	out[0] = 0x4a;
	out[1] = 0x52;
	out[2] = 0x4d;
	out[3] = 0x49;
	out[4] = 0x00;
	out[5] = 0x02;
	out[6] = JRMP_STREAM;
	return 1;
}

static int stub_from_value(jv *v, jmx_stub_copy *out, const char *fallback)
{
	if (!v || v->kind != JV_STUB || v->port <= 0 || v->port > 65535 || v->objid_len != 22 || !out)
		return 0;
	strlcpy(out->host, v->host[0] ? v->host : (fallback ? fallback : ""), sizeof(out->host));
	if (!out->host[0])
		return 0;
	out->port = v->port;
	out->ssl = v->ssl ? 1 : 0;
	memcpy(out->objid, v->objid, 22);
	return 1;
}

static int encode_call(const uint8_t *objid, int op, int64_t hash, const uint8_t *args, size_t arglen,
	uint8_t **out, size_t *outlen)
{
	buf b = {0};
	uint8_t head[36];
	uint32_t uop = (uint32_t)op;
	uint64_t uhash = (uint64_t)hash;
	int i;

	if (!objid || !out || !outlen)
		return 0;
	/* ObjID, operation, and method hash are ObjectOutput primitives: one 34-byte block. */
	head[0] = TC_BLOCKDATA;
	head[1] = 34;
	memcpy(head + 2, objid, 22);
	head[24] = (uint8_t)(uop >> 24);
	head[25] = (uint8_t)(uop >> 16);
	head[26] = (uint8_t)(uop >> 8);
	head[27] = (uint8_t)uop;
	for (i = 0; i < 8; i++)
		head[28 + i] = (uint8_t)(uhash >> (56 - 8 * i));
	if (!buf_u8(&b, JRMP_CALL) || !ser_header(&b) || !buf_put(&b, head, sizeof(head)) ||
	    (arglen && !buf_put(&b, args, arglen))) {
		free(b.p);
		return 0;
	}
	*out = b.p;
	*outlen = b.n;
	return 1;
}

static int encode_phase_call(jmx_session *s, uint8_t **out, size_t *outlen)
{
	buf args = {0};
	uint8_t regid[22];
	int ok = 0;

	if (s->phase == JMX_PHASE_LOOKUP) {
		registry_objid(regid);
		if (!buf_string(&args, s->bind_name)) {
			free(args.p);
			return 0;
		}
		ok = encode_call(regid, REGISTRY_LOOKUP_OP, REGISTRY_INTERFACE_HASH, args.p, args.n, out, outlen);
		free(args.p);
		return ok;
	}
	if (s->phase == JMX_PHASE_NEWCLIENT) {
		if (jmx_cfg_auth_enabled(s->cfg)) {
			char *pair[2];
			int ok_auth;
			pair[0] = s->user;
			pair[1] = s->pass;
			ok_auth = buf_string_array(&args, pair, 2) &&
				encode_call(s->server.objid, -1, HASH_NEWCLIENT, args.p, args.n, out, outlen);
			free(args.p);
			return ok_auth;
		}
		{
			uint8_t nul = TC_NULL;
			return encode_call(s->server.objid, -1, HASH_NEWCLIENT, &nul, 1, out, outlen);
		}
	}
	if (s->phase == JMX_PHASE_QUERY) {
		uint8_t *mo = NULL;
		size_t molen = 0;
		if (!jmx_ser_write_marshalled_null(&mo, &molen) || molen < 4) {
			free(mo);
			return 0;
		}
		ok = buf_u8(&args, TC_NULL) && buf_put(&args, mo + 4, molen - 4) && buf_u8(&args, TC_NULL);
		free(mo);
		if (ok)
			ok = encode_call(s->conn.objid, -1, HASH_QUERYNAMES, args.p, args.n, out, outlen);
		free(args.p);
		return ok;
	}
	if (s->phase == JMX_PHASE_INFO || s->phase == JMX_PHASE_ATTRS || s->phase == JMX_PHASE_ATTR1) {
		uint8_t *on = NULL;
		size_t onlen = 0;
		const char *nm;

		if (s->name_i < 0 || s->name_i >= s->nnames || !s->names)
			return 0;
		nm = s->names[s->name_i];
		if (!jmx_ser_write_object_name(&on, &onlen, nm) || onlen < 4) {
			free(on);
			return 0;
		}
		ok = buf_put(&args, on + 4, onlen - 4);
		free(on);
		if (ok && s->phase == JMX_PHASE_ATTRS)
			ok = buf_string_array(&args, s->attrs, s->nattrs);
		if (ok && s->phase == JMX_PHASE_ATTR1) {
			if (s->attr_i < 0 || s->attr_i >= s->nattrs || !s->attrs || !s->attrs[s->attr_i])
				ok = 0;
			else
				ok = buf_string(&args, s->attrs[s->attr_i]);
		}
		if (ok)
			ok = buf_u8(&args, TC_NULL);
		if (ok) {
			int64_t hash = HASH_GETMBEANINFO;
			if (s->phase == JMX_PHASE_ATTRS)
				hash = HASH_GETATTRIBUTES;
			else if (s->phase == JMX_PHASE_ATTR1)
				hash = HASH_GETATTRIBUTE;
			ok = encode_call(s->conn.objid, -1, hash, args.p, args.n, out, outlen);
		}
		free(args.p);
		return ok;
	}
	if (s->phase == JMX_PHASE_CLOSE)
		return encode_call(s->conn.objid, -1, HASH_CLOSE, NULL, 0, out, outlen);
	return 0;
}

static int handshake_reply_len(const uint8_t *data, size_t n, size_t *need)
{
	uint16_t hlen;

	if (n < 1)
		return 0;
	if (data[0] != JRMP_ACK)
		return -1;
	if (n < 3)
		return 0;
	hlen = (uint16_t)(((uint16_t)data[1] << 8) | data[2]);
	if (hlen > 512)
		return -1;
	*need = 3u + (size_t)hlen + 4u;
	if (n < *need)
		return 0;
	return 1;
}

static void session_fail(jmx_session *s, const char *msg)
{
	if (!s)
		return;
	s->active = 0;
	s->reconnect = 0;
	seterr(s->err, sizeof(s->err), msg ? msg : "jmx scrape failed");
}

static int session_set_hop(jmx_session *s, const jmx_stub_copy *stub)
{
	if (!s || !stub || !stub->host[0] || stub->port <= 0)
		return 0;
	strlcpy(s->hop_host, stub->host, sizeof(s->hop_host));
	s->hop_port = stub->port;
	if (stub->ssl && s->connector_tls == JMX_TLS_OFF) {
		session_fail(s, "jmx connector requires TLS");
		return 0;
	}
	s->hop_tls = (stub->ssl || s->connector_tls == JMX_TLS_ON) ? 1 : 0;
	s->hop_retry = 0;
	s->reconnect = 1;
	s->wait = JMX_WAIT_HANDSHAKE;
	return 1;
}

static void filter_and_cap_names(jmx_session *s)
{
	int i;
	int n = 0;

	if (!s || !s->names)
		return;
	for (i = 0; i < s->nnames; i++) {
		if (s->names[i] && jmx_object_allowed(s->cfg, s->object_glob, s->names[i])) {
			if (n >= JMX_MAX_MBEANS) {
				s->names_truncated = 1;
				free(s->names[i]);
				s->names[i] = NULL;
				continue;
			}
			s->names[n++] = s->names[i];
			if (n - 1 != i)
				s->names[i] = NULL;
		} else {
			free(s->names[i]);
			s->names[i] = NULL;
		}
	}
	s->nnames = n;
}

static int next_mbean_call(jmx_session *s, uint8_t **out, size_t *outlen)
{
	free_names(s->attrs, s->nattrs);
	s->attrs = NULL;
	s->nattrs = 0;

	while (s->name_i < s->nnames && s->samples < JMX_MAX_SAMPLES) {
		if (s->names[s->name_i] && jmx_object_allowed(s->cfg, s->object_glob, s->names[s->name_i])) {
			uint8_t *call = NULL;
			size_t call_len = 0;
			s->phase = JMX_PHASE_INFO;
			if (encode_phase_call(s, &call, &call_len)) {
				*out = call;
				*outlen = call_len;
				return 1;
			}
			/* One unreadable name must not abort the scrape. */
			free(call);
		}
		s->name_i++;
	}
	s->phase = JMX_PHASE_CLOSE;
	return encode_phase_call(s, out, outlen);
}

jmx_session *jmx_session_create(void)
{
	return calloc(1, sizeof(jmx_session));
}

void jmx_session_destroy(jmx_session *s)
{
	if (!s)
		return;
	free_names(s->names, s->nnames);
	free_names(s->attrs, s->nattrs);
	memset(s->pass, 0, sizeof(s->pass));
	memset(s->user, 0, sizeof(s->user));
	free(s);
}

void jmx_session_configure(jmx_session *s, const jmx_target_cfg *cfg)
{
	if (!s)
		return;
	s->cfg = cfg;
	s->connector_tls = cfg ? cfg->connector_tls : JMX_TLS_AUTO;
	memset(s->user, 0, sizeof(s->user));
	memset(s->pass, 0, sizeof(s->pass));
	if (cfg && cfg->username && strlen(cfg->username) < sizeof(s->user))
		strlcpy(s->user, cfg->username, sizeof(s->user));
	if (cfg && cfg->password && strlen(cfg->password) < sizeof(s->pass))
		strlcpy(s->pass, cfg->password, sizeof(s->pass));
}

int jmx_session_start(jmx_session *s, const char *host, int port, int registry_tls,
	const char *bind_name, const char *object_glob)
{
	if (!s || !host || !host[0] || port <= 0 || port > 65535 || !bind_name || !bind_name[0])
		return 0;
	free_names(s->names, s->nnames);
	free_names(s->attrs, s->nattrs);
	s->names = NULL;
	s->nnames = 0;
	s->attrs = NULL;
	s->nattrs = 0;
	strlcpy(s->reg_host, host, sizeof(s->reg_host));
	s->reg_port = port;
	s->reg_tls = registry_tls ? 1 : 0;
	strlcpy(s->bind_name, bind_name, sizeof(s->bind_name));
	strlcpy(s->object_glob, object_glob && object_glob[0] ? object_glob : "*", sizeof(s->object_glob));
	strlcpy(s->hop_host, s->reg_host, sizeof(s->hop_host));
	s->hop_port = s->reg_port;
	s->hop_tls = s->reg_tls;
	s->hop_retry = 0;
	s->active = 1;
	s->reconnect = 0;
	s->wait = JMX_WAIT_HANDSHAKE;
	s->phase = JMX_PHASE_LOOKUP;
	s->name_i = 0;
	s->attr_i = 0;
	s->fallback = 0;
	s->mbeans = 0;
	s->samples = 0;
	s->names_truncated = 0;
	s->attrs_truncated = 0;
	s->err[0] = 0;
	memset(&s->server, 0, sizeof(s->server));
	memset(&s->conn, 0, sizeof(s->conn));
	return 1;
}

void jmx_session_connection_open(jmx_session *s)
{
	if (!s || !s->active)
		return;
	s->reconnect = 0;
	s->wait = JMX_WAIT_HANDSHAKE;
}

int jmx_session_active(const jmx_session *s)
{
	return s && s->active;
}

int jmx_session_wants_reconnect(const jmx_session *s)
{
	return s && s->active && s->reconnect;
}

void jmx_session_clear_reconnect(jmx_session *s)
{
	if (s)
		s->reconnect = 0;
}

const char *jmx_session_host(const jmx_session *s)
{
	return s ? s->hop_host : "";
}

int jmx_session_port(const jmx_session *s)
{
	return s ? s->hop_port : 0;
}

int jmx_session_tls(const jmx_session *s)
{
	return s && s->hop_tls;
}

int jmx_session_retry_registry_host(jmx_session *s)
{
	if (!s || !s->active || s->hop_retry)
		return 0;
	if (!strcmp(s->hop_host, s->reg_host))
		return 0;
	strlcpy(s->hop_host, s->reg_host, sizeof(s->hop_host));
	s->hop_retry = 1;
	s->reconnect = 1;
	s->wait = JMX_WAIT_HANDSHAKE;
	return 1;
}

void jmx_session_abort(jmx_session *s, const char *msg)
{
	session_fail(s, msg);
}

const char *jmx_session_error(const jmx_session *s)
{
	return s && s->err[0] ? s->err : "jmx scrape failed";
}

int jmx_session_mbeans(const jmx_session *s)
{
	return s ? s->mbeans : 0;
}

int jmx_session_samples(const jmx_session *s)
{
	return s ? s->samples : 0;
}

int jmx_session_names_truncated(const jmx_session *s)
{
	return s ? s->names_truncated : 0;
}

int jmx_session_attrs_truncated(const jmx_session *s)
{
	return s ? s->attrs_truncated : 0;
}

int jmx_session_ready(const jmx_session *s, const uint8_t *data, size_t n)
{
	size_t need = 0;
	int hs;

	if (!s || !s->active || !data)
		return 0;
	if (n > (size_t)JMX_MAX_PACKET)
		return 1;
	if (s->wait == JMX_WAIT_HANDSHAKE) {
		hs = handshake_reply_len(data, n, &need);
		return hs != 0;
	}
	if (n < 1)
		return 0;
	if (data[0] == JRMP_PING || data[0] != JRMP_RETURN)
		return 1;
	if (n < 21)
		return 0;
	{
		rd trial;
		char perr[256];
		jv *val;
		int is_void = 0;
		int is_exception = 0;

		perr[0] = 0;
		val = parse_return_value((uint8_t *)data + 1, n - 1, &trial,
			s->phase == JMX_PHASE_CLOSE, &is_void, &is_exception, perr, sizeof(perr));
		(void)is_exception;
		rd_free(&trial);
		if (val || is_void)
			return 1;
		if (perr[0] && !strstr(perr, "truncated"))
			return 1;
		return 0;
	}
}

static int feed_handshake(jmx_session *s, const uint8_t *data, size_t n, size_t *consumed,
	uint8_t **out, size_t *outlen)
{
	size_t need = 0;
	int hs = handshake_reply_len(data, n, &need);
	buf reply = {0};
	uint8_t *call = NULL;
	size_t call_len = 0;

	if (hs <= 0) {
		session_fail(s, hs < 0 ? "jmx JRMP handshake failed" : "jmx JRMP handshake truncated");
		return JMX_STEP_FAIL;
	}
	if (!buf_utf(&reply, "127.0.0.1") || !buf_u32(&reply, 0) || !encode_phase_call(s, &call, &call_len)) {
		free(reply.p);
		free(call);
		session_fail(s, "jmx call encode failed");
		return JMX_STEP_FAIL;
	}
	*out = malloc(reply.n + call_len);
	if (!*out) {
		free(reply.p);
		free(call);
		session_fail(s, "out of memory");
		return JMX_STEP_FAIL;
	}
	memcpy(*out, reply.p, reply.n);
	memcpy(*out + reply.n, call, call_len);
	*outlen = reply.n + call_len;
	free(reply.p);
	free(call);
	s->wait = JMX_WAIT_RETURN;
	*consumed = need;
	return JMX_STEP_WRITE;
}

static int feed_return(jmx_session *s, const uint8_t *data, size_t n, size_t *consumed,
	jmx_sample_fn cb, void *arg, uint8_t **out, size_t *outlen)
{
	rd r;
	jv *val;
	char perr[256];
	int soft = 0;
	int is_exception = 0;

	if (n < 1) {
		*consumed = 0;
		return JMX_STEP_MORE;
	}
	if (data[0] == JRMP_PING) {
		*out = malloc(1);
		if (!*out) {
			session_fail(s, "out of memory");
			return JMX_STEP_FAIL;
		}
		(*out)[0] = JRMP_PINGACK;
		*outlen = 1;
		*consumed = 1;
		return JMX_STEP_WRITE;
	}
	if (data[0] != JRMP_RETURN) {
		session_fail(s, "jmx unexpected transport opcode");
		return JMX_STEP_FAIL;
	}

	perr[0] = 0;
	{
		int is_void = 0;
		val = parse_return_value((uint8_t *)data + 1, n - 1, &r,
			s->phase == JMX_PHASE_CLOSE, &is_void, &is_exception, perr, sizeof(perr));
		if (!val && is_void) {
			*consumed = 1 + (size_t)(r.p - (data + 1));
			rd_free(&r);
			s->active = 0;
			s->err[0] = 0;
			return JMX_STEP_DONE;
		}
	}
	if (!val) {
		if (perr[0] && strstr(perr, "truncated")) {
			rd_free(&r);
			*consumed = 0;
			return JMX_STEP_MORE;
		}
		/* A finished exception reply must be consumed. Otherwise the handler
		 * feeds the same bytes again and every later call sees this exception. */
		*consumed = 1 + (size_t)(r.p - (data + 1));
		if (*consumed > n)
			*consumed = n;
		rd_free(&r);
		if (is_exception && (s->phase == JMX_PHASE_INFO || s->phase == JMX_PHASE_ATTRS ||
		    s->phase == JMX_PHASE_ATTR1 || s->phase == JMX_PHASE_CLOSE))
			soft = 1;
		if (!soft) {
			if (is_exception && s->phase == JMX_PHASE_NEWCLIENT && jmx_cfg_auth_enabled(s->cfg)) {
				char msg[256];
				snprintf(msg, sizeof(msg), "jmx authentication failed: %s",
					perr[0] ? perr : "remote exception");
				session_fail(s, msg);
			} else {
				session_fail(s, perr[0] ? perr : "jmx return parse failed");
			}
			return JMX_STEP_FAIL;
		}
		if (s->phase == JMX_PHASE_CLOSE) {
			s->active = 0;
			s->err[0] = 0;
			return JMX_STEP_DONE;
		}
		if (s->phase == JMX_PHASE_ATTRS) {
			s->fallback = 1;
			s->attr_i = 0;
			s->phase = JMX_PHASE_ATTR1;
			if (!encode_phase_call(s, out, outlen)) {
				session_fail(s, "jmx call encode failed");
				return JMX_STEP_FAIL;
			}
			return JMX_STEP_WRITE;
		}
		if (s->phase == JMX_PHASE_ATTR1) {
			s->attr_i++;
			if (s->attr_i < s->nattrs) {
				if (!encode_phase_call(s, out, outlen)) {
					session_fail(s, "jmx call encode failed");
					return JMX_STEP_FAIL;
				}
				return JMX_STEP_WRITE;
			}
			s->fallback = 0;
			s->mbeans++;
		}
		s->name_i++;
		if (!next_mbean_call(s, out, outlen)) {
			session_fail(s, "jmx call encode failed");
			return JMX_STEP_FAIL;
		}
		return JMX_STEP_WRITE;
	}

	*consumed = 1 + (size_t)(r.p - (data + 1));
	if (*consumed > n)
		*consumed = n;

	if (s->phase == JMX_PHASE_LOOKUP) {
		if (!stub_from_value(val, &s->server, s->reg_host) || !session_set_hop(s, &s->server)) {
			rd_free(&r);
			if (s->active)
				session_fail(s, "jmx registry lookup did not return an RMI stub");
			return JMX_STEP_FAIL;
		}
		s->phase = JMX_PHASE_NEWCLIENT;
		rd_free(&r);
		return JMX_STEP_RECONNECT;
	}
	if (s->phase == JMX_PHASE_NEWCLIENT) {
		if (!stub_from_value(val, &s->conn, s->server.host)) {
			rd_free(&r);
			session_fail(s, "jmx newClient did not return a connection stub");
			return JMX_STEP_FAIL;
		}
		rd_free(&r);
		if (s->conn.port != s->server.port || s->conn.ssl != s->server.ssl ||
		    strcmp(s->conn.host, s->server.host)) {
			if (!session_set_hop(s, &s->conn)) {
				if (s->active)
					session_fail(s, "jmx connection stub endpoint missing");
				return JMX_STEP_FAIL;
			}
			s->phase = JMX_PHASE_QUERY;
			return JMX_STEP_RECONNECT;
		}
		s->phase = JMX_PHASE_QUERY;
		if (!encode_phase_call(s, out, outlen)) {
			session_fail(s, "jmx query marshal failed");
			return JMX_STEP_FAIL;
		}
		return JMX_STEP_WRITE;
	}
	if (s->phase == JMX_PHASE_QUERY) {
		int ok = collect_names(val, &s->names, &s->nnames);
		rd_free(&r);
		if (!ok) {
			session_fail(s, "jmx queryNames parse failed");
			return JMX_STEP_FAIL;
		}
		filter_and_cap_names(s);
		s->name_i = 0;
		if (!next_mbean_call(s, out, outlen)) {
			session_fail(s, "jmx call encode failed");
			return JMX_STEP_FAIL;
		}
		return JMX_STEP_WRITE;
	}
	if (s->phase == JMX_PHASE_INFO) {
		int attr_cut = 0;
		int ok = readable_attrs(val, s->names[s->name_i], s->cfg, &s->attrs, &s->nattrs, &attr_cut);
		if (attr_cut)
			s->attrs_truncated = 1;
		rd_free(&r);
		if (!ok || s->nattrs == 0) {
			free_names(s->attrs, s->nattrs);
			s->attrs = NULL;
			s->nattrs = 0;
			s->name_i++;
			if (!next_mbean_call(s, out, outlen)) {
				session_fail(s, "jmx call encode failed");
				return JMX_STEP_FAIL;
			}
			return JMX_STEP_WRITE;
		}
		s->phase = JMX_PHASE_ATTRS;
		if (!encode_phase_call(s, out, outlen)) {
			session_fail(s, "jmx call encode failed");
			return JMX_STEP_FAIL;
		}
		return JMX_STEP_WRITE;
	}
	if (s->phase == JMX_PHASE_ATTRS) {
		int a;
		int missing = 0;
		if (val && (val->kind == JV_OBJ || val->kind == JV_ARR) && cb) {
			for (a = 0; a < val->nel; a++) {
				jv *at = val->el[a];
				jv *nm = jv_field(at, "name");
				jv *attrv = jv_field(at, "value");
				int wanted = 0;
				int b;
				if (!nm || nm->kind != JV_STR)
					continue;
				for (b = 0; b < s->nattrs; b++) {
					if (s->attrs[b] && !strcmp(nm->s, s->attrs[b])) {
						wanted = 1;
						break;
					}
				}
				if (wanted)
					emit_value(cb, arg, s->names[s->name_i], nm->s, attrv, &s->samples,
						s->cfg && s->cfg->exporter_names);
			}
			for (a = 0; a < s->nattrs; a++) {
				int found = 0;
				int b;
				for (b = 0; b < val->nel; b++) {
					jv *nm = jv_field(val->el[b], "name");
					if (nm && nm->kind == JV_STR && s->attrs[a] && !strcmp(nm->s, s->attrs[a])) {
						found = 1;
						break;
					}
				}
				if (!found)
					missing = 1;
			}
		} else {
			missing = 1;
		}
		if (missing && val && s->nattrs > 0) {
			char **keep = calloc((size_t)s->nattrs, sizeof(*keep));
			int kn = 0;
			if (keep) {
				for (a = 0; a < s->nattrs; a++) {
					int found = 0;
					int b;
					if (val->kind == JV_OBJ || val->kind == JV_ARR) {
						for (b = 0; b < val->nel; b++) {
							jv *nm = jv_field(val->el[b], "name");
							if (nm && nm->kind == JV_STR && s->attrs[a] && !strcmp(nm->s, s->attrs[a])) {
								found = 1;
								break;
							}
						}
					}
					if (!found && s->attrs[a])
						keep[kn++] = s->attrs[a];
					else
						free(s->attrs[a]);
				}
				free(s->attrs);
				s->attrs = keep;
				s->nattrs = kn;
			}
		}
		rd_free(&r);
		if (missing && s->nattrs > 0) {
			s->fallback = 1;
			s->attr_i = 0;
			s->phase = JMX_PHASE_ATTR1;
			if (!encode_phase_call(s, out, outlen)) {
				session_fail(s, "jmx call encode failed");
				return JMX_STEP_FAIL;
			}
			return JMX_STEP_WRITE;
		}
		s->mbeans++;
		s->name_i++;
		if (!next_mbean_call(s, out, outlen)) {
			session_fail(s, "jmx call encode failed");
			return JMX_STEP_FAIL;
		}
		return JMX_STEP_WRITE;
	}
	if (s->phase == JMX_PHASE_ATTR1) {
		if (cb)
			emit_value(cb, arg, s->names[s->name_i], s->attrs[s->attr_i], val, &s->samples,
				s->cfg && s->cfg->exporter_names);
		rd_free(&r);
		s->attr_i++;
		if (s->attr_i < s->nattrs) {
			if (!encode_phase_call(s, out, outlen)) {
				session_fail(s, "jmx call encode failed");
				return JMX_STEP_FAIL;
			}
			return JMX_STEP_WRITE;
		}
		s->fallback = 0;
		s->mbeans++;
		s->name_i++;
		if (!next_mbean_call(s, out, outlen)) {
			session_fail(s, "jmx call encode failed");
			return JMX_STEP_FAIL;
		}
		return JMX_STEP_WRITE;
	}

	rd_free(&r);
	s->active = 0;
	s->err[0] = 0;
	return JMX_STEP_DONE;
}

int jmx_session_feed(jmx_session *s, const uint8_t *data, size_t n, size_t *consumed,
	jmx_sample_fn cb, void *arg, uint8_t **out, size_t *outlen)
{
	if (consumed)
		*consumed = 0;
	if (out)
		*out = NULL;
	if (outlen)
		*outlen = 0;
	if (!s || !s->active || !data || !consumed || !out || !outlen)
		return JMX_STEP_FAIL;
	if (n > (size_t)JMX_MAX_PACKET) {
		char msg[96];
		snprintf(msg, sizeof(msg), "jmx response too large (limit %d)", JMX_MAX_PACKET);
		session_fail(s, msg);
		return JMX_STEP_FAIL;
	}
	if (s->wait == JMX_WAIT_HANDSHAKE)
		return feed_handshake(s, data, n, consumed, out, outlen);
	return feed_return(s, data, n, consumed, cb, arg, out, outlen);
}

int jmx_ser_write_string_array(uint8_t **out, size_t *outlen, const char *a, const char *b)
{
	buf body = {0};
	char *items[2];

	if (!out || !outlen)
		return 0;
	items[0] = (char *)(a ? a : "");
	items[1] = (char *)(b ? b : "");
	if (!ser_header(&body) || !buf_string_array(&body, items, 2)) {
		free(body.p);
		return 0;
	}
	*out = body.p;
	*outlen = body.n;
	return 1;
}

int jmx_stub_inspect(const uint8_t *ann, size_t n, char *host, size_t hostlen, int *port, int *ssl,
	char *err, size_t errsz)
{
	jv v;

	if (err && errsz)
		err[0] = 0;
	if (!ann || !host || !port || !ssl)
		return 0;
	memset(&v, 0, sizeof(v));
	v.ann = (uint8_t *)ann;
	v.ann_len = n;
	if (!parse_stub_ann(&v) || v.kind != JV_STUB) {
		if (err && errsz)
			strlcpy(err, "jmx stub annotation is malformed or unsupported", errsz);
		return 0;
	}
	strlcpy(host, v.host, hostlen);
	*port = v.port;
	*ssl = v.ssl ? 1 : 0;
	return 1;
}

int jmx_test_flatten_value(const uint8_t *stream, size_t n, jmx_sample_fn cb, void *arg,
	char *err, size_t errsz)
{
	rd r;
	jv *val;
	int samples = 0;

	if (err && errsz)
		err[0] = 0;
	if (!stream || n < 5 || !cb)
		return 0;
	memset(&r, 0, sizeof(r));
	r.p = stream;
	r.end = stream + n;
	if (stream[0] != 0xac || stream[1] != 0xed || stream[2] != 0x00 || stream[3] != 0x05) {
		seterr(err, errsz, "not a java serialization stream");
		return 0;
	}
	r.p += 4;
	val = rd_content(&r);
	if (!val) {
		seterr(err, errsz, r.err[0] ? r.err : "jmx value parse failed");
		rd_free(&r);
		return 0;
	}
	emit_value(cb, arg, "test:type=Value", "Value", val, &samples, 0);
	rd_free(&r);
	return 1;
}

int jmx_test_stub_stream(const uint8_t *stream, size_t n, char *host, size_t hostlen, int *port, int *ssl,
	char *err, size_t errsz)
{
	rd r;
	jv *val;

	if (err && errsz)
		err[0] = 0;
	if (!stream || n < 5 || !host || !port || !ssl)
		return 0;
	memset(&r, 0, sizeof(r));
	r.p = stream;
	r.end = stream + n;
	if (stream[0] != 0xac || stream[1] != 0xed) {
		seterr(err, errsz, "not a java serialization stream");
		return 0;
	}
	r.p += 4;
	val = rd_content(&r);
	if (!val || val->kind != JV_STUB) {
		seterr(err, errsz, r.err[0] ? r.err : "serialized object is not an RMI stub");
		rd_free(&r);
		return 0;
	}
	strlcpy(host, val->host, hostlen);
	*port = val->port;
	*ssl = val->ssl ? 1 : 0;
	rd_free(&r);
	return 1;
}
