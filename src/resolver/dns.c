#include "resolver/dns.h"

#include <arpa/inet.h>
#include <stdlib.h>
#include <string.h>

void dns_free(dns_t* dns)
{
	free(dns->questions);
	free(dns->answers);
	free(dns->authorities);
	free(dns->addtionals);
	dns->questions = NULL;
	dns->answers = NULL;
	dns->authorities = NULL;
	dns->addtionals = NULL;
}

int dns_name_encode(const char* domain, char* buf, size_t buflen)
{
	const char* p = domain;
	char* out = buf;
	char* plen = NULL;
	int len = 0;
	size_t used = 0;

	if (!domain || !buf || buflen < 2)
		return -1;

	plen = out++;
	used = 1;

	while (*p != '\0') {
		if (*p != '.') {
			if (len >= 63)
				return -1;
			if (used + 1 > buflen)
				return -1;
			*out++ = *p;
			used++;
			len++;
		} else {
			if (len > 63)
				return -1;
			*plen = (char)len;
			if (used + 1 > buflen)
				return -1;
			plen = out++;
			used++;
			len = 0;
		}
		++p;
	}
	if (len > 63)
		return -1;
	*plen = (char)len;
	if (used + 1 > buflen)
		return -1;
	*out++ = '\0';
	used++;
	return (int)used;
}

int dns_name_decode(const char* buf, size_t buflen, char* domain)
{
	if (!buf || buflen == 0)
		return -1;
	return dns_name_decode_msg(buf, buf, buf + buflen, domain);
}

int dns_name_decode_msg(const char* buf, const char* msg, const char* end, char* domain)
{
	const char* p = buf;
	char *out = domain;
	size_t out_left = DNS_NAME_MAXLEN;
	int consumed = 0;
	int jumped = 0;
	int steps = 0;

#define DNS_NAME_DECODE_FAIL() do { *out = '\0'; return -1; } while (0)

	if (!buf || !msg || !end || end <= msg || !domain || out_left == 0)
		DNS_NAME_DECODE_FAIL();
	if (p < msg || p >= end)
		DNS_NAME_DECODE_FAIL();

	while (1) {
		if (++steps > 128)
			DNS_NAME_DECODE_FAIL();

		if (p < msg || p >= end)
			DNS_NAME_DECODE_FAIL();

		if (((uint8_t)*p & 0xc0) == 0xc0) {
			uint16_t offset;

			if (p + 1 >= end)
				DNS_NAME_DECODE_FAIL();
			offset = ((uint16_t)((uint8_t)*p & 0x3f) << 8) | (uint8_t)*(p + 1);
			if (!jumped && offset >= (size_t)(buf - msg))
				DNS_NAME_DECODE_FAIL();
			if ((size_t)(end - msg) <= offset)
				DNS_NAME_DECODE_FAIL();
			if (!jumped) {
				consumed += 2;
				jumped = 1;
			}
			p = msg + offset;
			if (p < msg || p >= end)
				DNS_NAME_DECODE_FAIL();
			continue;
		}

		int len = (uint8_t)*p++;
		if (!jumped)
			++consumed;

		if (len == 0) {
			if (out != domain)
				--out;
			*out = '\0';
			return consumed;
		}

		if (len > 63)
			DNS_NAME_DECODE_FAIL();

		if (p < msg || (size_t)len > (size_t)(end - p))
			DNS_NAME_DECODE_FAIL();

		// label bytes + trailing '.' + NUL
		if (out_left < (size_t)len + 2)
			DNS_NAME_DECODE_FAIL();

		while (len-- > 0) {
			*out++ = *p++;
			--out_left;
			if (!jumped)
				++consumed;
		}
		*out++ = '.';
		--out_left;
	}
}

int dns_rr_pack(dns_rr_t* rr, char* buf, int len)
{
	char* p = buf;
	char encoded_name[256];
	int encoded_namelen = dns_name_encode(rr->name, encoded_name, sizeof(encoded_name));
	int packetlen;

	if (encoded_namelen < 0)
		return -1;

	packetlen = encoded_namelen + 2 + 2 + (rr->data ? (4 + 2 + rr->datalen) : 0);

	if (len < packetlen)
		return -1;

	memcpy(p, encoded_name, encoded_namelen);
	p += encoded_namelen;
	*(uint16_t*)p = htons(rr->rtype);
	p += 2;
	*(uint16_t*)p = htons(rr->rclass);
	p += 2;

	if (rr->datalen && rr->data) {
		*(uint32_t*)p = htonl(rr->ttl);
		p += 4;
		*(uint16_t*)p = htons(rr->datalen);
		p += 2;
		memcpy(p, rr->data, rr->datalen);
		p += rr->datalen;
	}
	return (int)(p - buf);
}

int dns_rr_unpack(char* buf, int len, dns_rr_t* rr, int is_question, const char* msg)
{
	char* p = buf;
	const char* end = buf + len;
	int off = 0;
	int namelen;

	memset(rr, 0, sizeof(*rr));
	if (len < 1)
		return -1;

	namelen = dns_name_decode_msg(p, msg, end, rr->name);
	if (namelen < 0)
		return -1;
	p += namelen;
	off += namelen;

	if (len < off + 4)
		return -1;
	rr->rtype = ntohs(*(uint16_t*)p);
	p += 2;
	rr->rclass = ntohs(*(uint16_t*)p);
	p += 2;
	off += 4;

	if (!is_question) {
		if (len < off + 6)
			return -1;
		rr->ttl = ntohl(*(uint32_t*)p);
		p += 4;
		rr->datalen = ntohs(*(uint16_t*)p);
		p += 2;
		off += 6;
		if (len < off + rr->datalen)
			return -1;
		rr->data = p;
		p += rr->datalen;
		off += rr->datalen;
	}
	return off;
}

int dns_pack(dns_t* dns, char* buf, int len)
{
	if (len < (int)sizeof(dnshdr_t))
		return -1;

	int off = 0;
	dnshdr_t htonhdr = dns->hdr;
	htonhdr.transaction_id = htons(dns->hdr.transaction_id);
	htonhdr.nquestion = htons(dns->hdr.nquestion);
	htonhdr.nanswer = htons(dns->hdr.nanswer);
	htonhdr.nauthority = htons(dns->hdr.nauthority);
	htonhdr.naddtional = htons(dns->hdr.naddtional);
	memcpy(buf, &htonhdr, sizeof(dnshdr_t));
	off += sizeof(dnshdr_t);

	for (int i = 0; i < dns->hdr.nquestion; ++i) {
		int packetlen = dns_rr_pack(dns->questions + i, buf + off, len - off);
		if (packetlen < 0)
			return -1;
		off += packetlen;
	}
	for (int i = 0; i < dns->hdr.nanswer; ++i) {
		int packetlen = dns_rr_pack(dns->answers + i, buf + off, len - off);
		if (packetlen < 0)
			return -1;
		off += packetlen;
	}
	for (int i = 0; i < dns->hdr.nauthority; ++i) {
		int packetlen = dns_rr_pack(dns->authorities + i, buf + off, len - off);
		if (packetlen < 0)
			return -1;
		off += packetlen;
	}
	for (int i = 0; i < dns->hdr.naddtional; ++i) {
		int packetlen = dns_rr_pack(dns->addtionals + i, buf + off, len - off);
		if (packetlen < 0)
			return -1;
		off += packetlen;
	}
	return off;
}

int dns_unpack(char* buf, int len, dns_t* dns)
{
	memset(dns, 0, sizeof(dns_t));
	if (len < (int)sizeof(dnshdr_t))
		return -1;

	int off = 0;
	dnshdr_t* hdr = &dns->hdr;
	memcpy(hdr, buf, sizeof(dnshdr_t));
	off += sizeof(dnshdr_t);
	hdr->transaction_id = ntohs(hdr->transaction_id);
	hdr->nquestion = ntohs(hdr->nquestion);
	hdr->nanswer = ntohs(hdr->nanswer);
	hdr->nauthority = ntohs(hdr->nauthority);
	hdr->naddtional = ntohs(hdr->naddtional);

	const char* msg = buf;

	if (hdr->nquestion) {
		dns->questions = calloc(hdr->nquestion, sizeof(dns_rr_t));
		if (!dns->questions)
			return -1;
		for (int i = 0; i < hdr->nquestion; ++i) {
			int packetlen = dns_rr_unpack(buf + off, len - off, dns->questions + i, 1, msg);
			if (packetlen < 0) {
				dns_free(dns);
				return -1;
			}
			off += packetlen;
		}
	}
	if (hdr->nanswer) {
		dns->answers = calloc(hdr->nanswer, sizeof(dns_rr_t));
		if (!dns->answers) {
			dns_free(dns);
			return -1;
		}
		for (int i = 0; i < hdr->nanswer; ++i) {
			int packetlen = dns_rr_unpack(buf + off, len - off, dns->answers + i, 0, msg);
			if (packetlen < 0) {
				dns_free(dns);
				return -1;
			}
			off += packetlen;
		}
	}
	if (hdr->nauthority) {
		dns->authorities = calloc(hdr->nauthority, sizeof(dns_rr_t));
		if (!dns->authorities) {
			dns_free(dns);
			return -1;
		}
		for (int i = 0; i < hdr->nauthority; ++i) {
			int packetlen = dns_rr_unpack(buf + off, len - off, dns->authorities + i, 0, msg);
			if (packetlen < 0) {
				dns_free(dns);
				return -1;
			}
			off += packetlen;
		}
	}
	if (hdr->naddtional) {
		dns->addtionals = calloc(hdr->naddtional, sizeof(dns_rr_t));
		if (!dns->addtionals) {
			dns_free(dns);
			return -1;
		}
		for (int i = 0; i < hdr->naddtional; ++i) {
			int packetlen = dns_rr_unpack(buf + off, len - off, dns->addtionals + i, 0, msg);
			if (packetlen < 0) {
				dns_free(dns);
				return -1;
			}
			off += packetlen;
		}
	}
	return off;
}