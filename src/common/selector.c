#include <string.h>
#include <pcre.h>
#include "dstructures/tommy.h"
#include <stdlib.h>
#include <stdio.h>
#include <inttypes.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>

#include "common/validator.h"
#include "common/numeric.h"
//#include "platform/platform.h"
#include "main.h"
#include "metric/namespace.h"

#define PLAIN_METRIC_SIZE 1000
#include "common/logs.h"

size_t get_file_size(const char *filename)
{
	struct stat st = {0};

	if (!filename || stat(filename, &st) != 0)
		return 0;
	return st.st_size;
}

size_t get_any_file_size(char *filename)
{
	FILE *fd = fopen(filename, "r");
	if (!fd)
		return 0;

	fseek(fd, 0, SEEK_END);
	size_t fdsize = ftell(fd)+1;
	fclose(fd);
	return fdsize;
}

uint64_t count_nl(char *buffer, uint64_t size) {
	uint64_t chars = 0;
	for(uint64_t i = 0; buffer[i] != 0 && i < size; ++i)
		if (buffer[i] == '\n')
			++chars;
	return chars;
}

uint64_t count_file_lines(char *filename) {
	uint64_t charcount = 0;
	int fd = open(filename, O_RDONLY);
	if (fd < 0)
		return 0;

	char buffer[65535];
	int64_t ret = 0;
	while ((ret = read(fd, buffer, 65534)) > 0)
	{
		buffer[ret] = 0;
		charcount += count_nl(buffer, ret);
	}
	close(fd);

	return charcount;
}

uint64_t get_file_atime(char *filename)
{
	struct stat st = {0};

	if (!filename || stat(filename, &st) != 0)
		return 0;
	return st.st_atime;
}

uint64_t selector_count_field(char *str, char *pattern, uint64_t sz)
{
	//printf("selector_count_field '%s' with size %d and pattern '%s'\n", str, sz, pattern);
	uint64_t cnt;
	uint64_t i;
	for (cnt = 0, i = 0; i < sz; i++, ++cnt)
		i += strcspn(str+i, pattern);
	//printf("cnt is %d\n", cnt);
	return cnt;
}

int sisdigit(const char *str)
{
	if (!str || !*str)
		return 0;

	uint8_t dot = 0;
	for (uint64_t i = 0; str[i] != 0; ++i)
	{
		if ((str[i] == '.') && (!dot))
			dot = 1;
		else if ((str[i] == '.') && (dot))
			return 0;
		else if (!isdigit((unsigned char)str[i]))
			return 0;
	}

	return 1;
}

uint64_t uint_min(uint64_t a, uint64_t b) {
	return a > b ? b : a;
}

char *ltrim(char *s)
{
	while(isspace((unsigned char)*s)) s++;
	return s;
}

char *rtrim(char *s)
{
	size_t len = strlen(s);
	if (!len)
		return s;
	char* back = s + len - 1;
	while (back >= s && isspace((unsigned char)*back))
		--back;
	*(back + 1) = '\0';
	return s;
}

char *trim(char *s)
{
	return rtrim(ltrim(s));
}

inline size_t strcspn_n(const char *s, const char *find, size_t max) {
	size_t ret = strcspn(s, find);
	return ret > max ? max : ret;
}

int64_t int_get_next(char *buf, size_t sz, char sep, uint64_t *cursor)
{
	for (; *cursor<sz; ++(*cursor))
	{
		for (; *cursor<sz && buf[*cursor]==sep; ++(*cursor));
		if (*cursor >= sz)
			return 0;
		if (isdigit((unsigned char)buf[*cursor]) || buf[*cursor] == '-')
		{
			int64_t ret = atoll(buf+(*cursor));
			for (; *cursor<sz && (isdigit((unsigned char)buf[*cursor]) || buf[*cursor] == '-'); ++(*cursor));
			++(*cursor);

			return ret;
		}
	}
	return 0;
}

double double_get_next(char *buf, char *sep, uint64_t *cursor)
{
	uint64_t end = strcspn(buf + *cursor, sep);
	double ret = strtod(buf + *cursor, NULL);

	//printf("cursor %d, end %d, ret %lf, '%s'\n", *cursor, end, ret, buf + *cursor);
	*cursor += end;

	return ret;
}

int64_t str_get_next(const char *buf, char *ret, uint64_t ret_sz, char *sep, uint64_t *cursor)
{
	uint64_t end = strcspn(buf + *cursor, sep);
	/*
	 * memcpy + explicit NUL — do not use strlcpy here. Our strlcpy (OpenBSD)
	 * walks src until '\0' after a truncated copy to compute the return length.
	 * Hot callers (cluster_sync_handler) pass slices of multi‑MB buffers that
	 * are only NUL-terminated at the very end; strlcpy would rescan the tail
	 * on every field and go O(n²) / 100% CPU.
	 */
	if (ret && ret_sz) {
		uint64_t copylen = end < (ret_sz - 1) ? end : (ret_sz - 1);
		memcpy(ret, buf + *cursor, copylen);
		ret[copylen] = 0;
	}
	(*cursor) += end;

	return end;
}

int64_t uint_get_next(char *buf, size_t sz, char sep, uint64_t *cursor)
{
	for (; *cursor<sz; ++(*cursor))
	{
		for (; *cursor<sz && buf[*cursor]==sep; ++(*cursor));
		if (*cursor >= sz)
			return 0;
		if (isdigit((unsigned char)buf[*cursor]) || buf[*cursor] == '-')
		{
			int64_t ret = strtoull(buf+(*cursor), NULL, 10);
			for (; *cursor<sz && (isdigit((unsigned char)buf[*cursor]) || buf[*cursor] == '-'); ++(*cursor));
			++(*cursor);

			return ret;
		}
	}
	return 0;
}

int64_t getkvfile(char *file)
{
	char temp[20];
	FILE *fd = fopen(file, "r");
	if (!fd)
		return 0;

	if ( !fgets(temp, 20, fd) )
	{
		fclose(fd);
		return 0;
	}

	fclose(fd);

	return atoll(temp);
}

int64_t getkvfile_uint(char *file)
{
	char temp[20];
	FILE *fd = fopen(file, "r");
	if (!fd)
		return 0;

	if ( !fgets(temp, 20, fd) )
	{
		fclose(fd);
		return 0;
	}

	fclose(fd);

	return strtoull(temp, NULL, 10);
}

int64_t getkvfile_ext(char *file, uint8_t *err)
{
	char temp[20];
	*err = 0;
	FILE *fd = fopen(file, "r");
	if (!fd)
	{
		*err = 1;
		return 0;
	}

	if ( !fgets(temp, 20, fd) )
	{
		fclose(fd);
		*err = 2;
		return 0;
	}

	fclose(fd);

	return atoll(temp);
}

int getkvfile_str(char *file, char *str, uint64_t size)
{
	FILE *fd = fopen(file, "r");
	if (!fd)
		return 0;

	if ( !fgets(str, size, fd) )
	{
		fclose(fd);
		return 0;
	}

	str[strcspn(str, "\r\n")] = 0;

	fclose(fd);
	return 1;
}

void str_tolower(char *str, size_t size)
{
	for(int i = 0; str[i] && i < size; i++)
		str[i] = tolower(str[i]);
}


string* string_init(size_t max)
{
	++max;
	string *ret = malloc(sizeof(*ret));
	ret->m = max;
	ret->s = malloc(max);
	*ret->s = 0;
	ret->l = 0;
	//printf("alloc: %p\n", ret->s);

	return ret;
}

string* string_new()
{
	string *ret = malloc(sizeof(*ret));
	ret->m = 0;
	ret->s = NULL;
	ret->l = 0;

	return ret;
}

void string_new_size(string *str, size_t len)
{
	if (!str->m)
	{
		str->m = len + 1;
		str->s = malloc(str->m);
		str->l = 0;
		*str->s = 0;
		return;
	}
	uint64_t newsize = str->m*2+len;
	str->s = realloc(str->s, newsize);
	str->m = newsize;
}

void string_null(string *str)
{
	if (str->s)
		*str->s = 0;
	str->l = 0;
}

void string_free(string *str)
{
	//printf("free: %p\n", str->s);
	if (str->s)
		free(str->s);
	free(str);
}

string* string_init_str(char *str, size_t max)
{
	string *ret = malloc(sizeof(*ret));
	ret->m = max;
	ret->s = str;
	*ret->s = 0;
	ret->l = 0;

	return ret;
}

string* string_init_add(char *str, size_t len, size_t max)
{
	string *ret = malloc(sizeof(*ret));
	ret->m = max;
	ret->s = str;
	ret->l = len;
	ret->s[len] = 0;

	return ret;
}


string* string_init_add_auto(char *str)
{
	string *ret = malloc(sizeof(*ret));
	ret->m = ret->l = strlen(str);
	ret->s = str;

	return ret;
}

string* string_init_dup(char *str)
{
	string *ret = malloc(sizeof(*ret));
	ret->m = ret->l = strlen(str);
	ret->s = strdup(str);

	return ret;
}

string* string_init_dupn(char *str, uint64_t size)
{
	string *ret = malloc(sizeof(*ret));
	ret->m = ret->l = size;
	ret->s = strndup(str, size);

	return ret;
}

string* string_string_init_dup(string *str)
{
	if (!str || !str->s)
		return NULL;
	string *ret = malloc(sizeof(*ret));
	if (!ret)
		return NULL;
	ret->l = str->l;
	ret->m = str->l + 1;
	ret->s = malloc(ret->m);
	if (!ret->s)
	{
		free(ret);
		return NULL;
	}
	memcpy(ret->s, str->s, str->l);
	ret->s[str->l] = '\0';
	return ret;
}

void string_cat(string *str, char *strcat, size_t len)
{
	size_t str_len = str->l;
	//printf("1212str_len=%zu\n", str_len);
	if(str_len+len >= str->m)
		string_new_size(str, len);

	size_t free_space = str->m > str_len ? str->m - str_len - 1 : 0;
	size_t copy_size = len < free_space ? len : free_space;
	//printf("+++++ string cat (%zu) +++++++\n%s\n", len, strcat);
	//printf("string '%s'\nstr_len=%zu\nstrcat='%s'\ncopy_size=%zu\nlen=%zu\n", str->s, str_len, strcat, copy_size+1, len);
	memcpy(str->s+str_len, strcat, copy_size);
	str->l += copy_size;
	str->s[str->l] = 0;
}

void string_vprintf(string *str, const char *fmt, va_list ap)
{
	if (!str || !fmt)
		return;

	va_list ap_copy;
	va_copy(ap_copy, ap);
	int needed = vsnprintf(NULL, 0, fmt, ap_copy);
	va_end(ap_copy);

	if (needed <= 0)
		return;

	if (str->l + (size_t)needed + 1 >= str->m) {

		size_t new_size = str->m ? str->m : 64;
		while (str->l + (size_t)needed + 1 >= new_size)
			new_size *= 2;

		string_new_size(str, new_size);
	}

	vsnprintf(str->s + str->l, str->m - str->l, fmt, ap);

	str->l += (size_t)needed;
	str->s[str->l] = '\0';
}


void string_sprintf(string *str, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	string_vprintf(str, fmt, ap);
	va_end(ap);
}

void string_string_cat(string *str, string *src)
{
	size_t str_len = str->l;
	size_t src_len = src->l;
	if(str_len+src_len >= str->m)
		string_new_size(str, src_len);

	memcpy(str->s+str_len, src->s, src_len);
	str->l += src_len;
	str->s[str->l] = 0;
}

void string_copy(string *dst, char *src, uint64_t src_len)
{
	if (!dst || !src)
		return;

	if (src_len >= dst->m)
		string_new_size(dst, src_len);

	if (src_len >= dst->m)
		src_len = dst->m > 0 ? dst->m - 1 : 0;

	memcpy(dst->s, src, src_len);
	dst->l = src_len;
	dst->s[dst->l] = 0;
}

void string_string_copy(string *dst, string *src)
{
	size_t src_len = src->l;

	if (src_len >= dst->m)
		string_new_size(dst, src_len);

	memcpy(dst->s, src->s, src_len);
	dst->l = src_len;
	dst->s[dst->l] = 0;
}

void string_merge(string *str, string *src)
{
	string_string_cat(str, src);
	string_free(src);
}

void string_uint(string *str, uint64_t u)
{
	/* UINT64_MAX needs 20 digits plus the NUL terminator. Use a buffer that
	   fits every value and the shared formatter so this cannot truncate. */
	char num[32];
	size_t len = metric_uint_format(num, sizeof(num), u);
	string_cat(str, num, len);
}

void string_int(string *str, int64_t i)
{
	/* INT64_MIN is "-9223372036854775808" (20 chars) plus the NUL. */
	char num[32];
	size_t len = metric_int_format(num, sizeof(num), i);
	string_cat(str, num, len);
}

void string_double(string *str, double d)
{
	char num[METRIC_NUMBER_MAX_TEXT];
	size_t len = metric_double_format(num, sizeof(num), d);
	string_cat(str, num, len);
}

void string_number(string *str, void* value, int8_t type)
{
	if (type == DATATYPE_INT)
		string_int(str, *(int64_t*)value);
	else if (type == DATATYPE_UINT)
		string_uint(str, *(uint64_t*)value);
	else if (type == DATATYPE_DOUBLE)
		string_double(str, *(double*)value);
}

void string_cat_label_value(string *str, const char *value, size_t len)
{
	size_t i;
	size_t run = 0;

	if (!str || !value)
		return;

	for (i = 0; i < len; i++)
	{
		const char *esc = NULL;
		size_t esclen = 0;
		switch (value[i])
		{
		case '\\': esc = "\\\\"; esclen = 2; break;
		case '"': esc = "\\\""; esclen = 2; break;
		case '\n':
		case '\r': esc = "\\n"; esclen = 2; break;
		default: break;
		}
		if (!esc)
			continue;
		if (i > run)
			string_cat(str, (char *)value + run, i - run);
		string_cat(str, (char *)esc, esclen);
		run = i + 1;
	}
	if (len > run)
		string_cat(str, (char *)value + run, len - run);
}

string* string_init_alloc(char *str, size_t max)
{
	if (!max)
		max = strlen(str);
	string *ret = malloc(sizeof(*ret));
	ret->m = max;
	ret->s = malloc(max+1);
	memcpy(ret->s, str, max);
	ret->s[max] = 0;
	ret->l = max;

	return ret;
}

void string_cut(string *str, uint64_t offset, size_t len)
{
	//printf("================%"u64":%zu:%zu================\n", offset, len, str->l);
	//printf("'%s'\n", str->s + offset);
	//puts("--------------------------------");
	if (!str)
		return;

	//if (offset == str->l)
	//	return;

	if (!len)
		return;

	if (!str->l)
		return;

	if (offset >= str->l)
		return;

	if (offset + len > str->l)
		len = str->l - offset;

	memmove(str->s + offset, str->s + offset + len, str->l - len - offset);
	str->l -= len;
	str->s[str->l] = 0;
}

void string_break(string *str, uint64_t start, uint64_t end)
{
	if (!str || !str->s)
		return;

	if (start >= str->l) {
		str->l = 0;
		str->s[0] = 0;
		return;
	}

	size_t stop = end ? (size_t)end : str->l;
	if (stop > str->l)
		stop = str->l;
	if (stop < start)
		stop = (size_t)start;

	size_t newend = stop - (size_t)start;
	if (start && newend)
		memmove(str->s, str->s + start, newend);
	str->l = newend;
	str->s[str->l] = 0;
}

int string_compare(string *str, char *cmp, uint64_t len)
{
	if (!str)
		return -1;

	if (!str->l)
		return -1;

	if (!cmp)
		return 1;

	if (!len)
		return 1;

	return strncmp(str->s, cmp, len);
}

void string_free_callback(char *data)
{
	string *str = (string*)data;
	string_free(str);
}

string_tokens *string_tokens_new()
{
	string_tokens *ret = calloc(1, sizeof(*ret));

	return ret;
}

void string_tokens_scale(string_tokens *st)
{
	if (!st)
		return;

	uint64_t max = st->m ? st->m * 2 : 2;

	string **new = calloc(1, sizeof(**new) * max);
	memcpy(new, st->str, st->l * sizeof(string));

	string **old = st->str;
	st->str = new;

	if (old)
		free(old);

	st->m = max;
}

uint8_t string_tokens_push(string_tokens *st, char *s, uint64_t l)
{
	if (!st)
		return  0;

	if (!st->m)
		string_tokens_scale(st);

	if (st->m <= st->l)
		string_tokens_scale(st);

	st->str[st->l] = string_init_add(s, l, l);

	++st->l;

	return 1;
}

uint8_t string_tokens_string_push(string_tokens *st, string *str)
{
	if (!st)
		return  0;

	if (!st->m)
		string_tokens_scale(st);

	if (st->m <= st->l)
		string_tokens_scale(st);

	st->str[st->l] = str;

	++st->l;

	return 1;
}

uint8_t string_tokens_push_dupn(string_tokens *st, char *s, uint64_t l)
{
	if (!st)
		return  0;

	if (!st->m)
		string_tokens_scale(st);

	if (st->m <= st->l)
		string_tokens_scale(st);

	st->str[st->l] = string_init_dupn(s, l);

	++st->l;

	return 1;
}

uint64_t string_tokens_check_or_add(string_tokens *st, char *s, uint64_t l)
{
	if (!st || !s)
		return 0;

	for (uint64_t i = 0; i < st->l; ++i) {
		if (st->str[i] && st->str[i]->l == l && !memcmp(st->str[i]->s, s, l))
			return i + 1;
	}

	if (!st->m)
		string_tokens_scale(st);

	if (st->m <= st->l)
		string_tokens_scale(st);

	st->str[st->l] = string_init_dupn(s, l);

	++st->l;

	return st->l;
}

string* string_tokens_join(string_tokens *st, char *sepsym, uint64_t seplen)
{
	string *joined = string_new();
	for (uint64_t i = 0; i < st->l; i++)
	{
		if (i)
			string_cat(joined, sepsym, seplen);
		string_string_cat(joined, st->str[i]);
	}
	return joined;
}

string_tokens* string_tokens_char_split_any(char *s, uint64_t l, char *sepsym)
{
	//if (strcspn(s, sepsym) == l)
	//	return NULL;

	string_tokens *splited = string_tokens_new();
	for (uint64_t i = 0; i < l;)
	{
		uint64_t size = strcspn(s + i, sepsym);
		string_tokens_push_dupn(splited, s + i, size);
		i += size;
		i += strspn(s + i, sepsym);
	}
	return splited;
}

/* Split on an exact multi-character separator (e.g. ", "), not a charset. */
string_tokens* string_tokens_char_split_literal(char *s, uint64_t l, char *sep)
{
	string_tokens *splited = string_tokens_new();
	if (!s)
		return splited;
	if (!sep || !*sep) {
		if (l)
			string_tokens_push_dupn(splited, s, l);
		return splited;
	}

	size_t seplen = strlen(sep);
	uint64_t i = 0;
	while (i <= l) {
		uint64_t start = i;
		while (i + seplen <= l && memcmp(s + i, sep, seplen) != 0)
			++i;
		if (i + seplen > l) {
			if (l > start)
				string_tokens_push_dupn(splited, s + start, l - start);
			break;
		}
		if (i > start)
			string_tokens_push_dupn(splited, s + start, i - start);
		i += seplen;
	}
	return splited;
}

string_tokens* string_tokens_split_any(string *s, char *sepsym)
{
	//if (strcspn(s->s, sepsym) == s->l)
	//	return NULL;

	string_tokens *splited = string_tokens_new();
	for (uint64_t i = 0; i < s->l;)
	{
		uint64_t size = strcspn(s->s + i, sepsym);
		string_tokens_push_dupn(splited, s->s + i, size);
		i += size;
		i += strspn(s->s + i, sepsym);
	}
	return splited;
}

json_t* string_tokens_json(string_tokens *st)
{
	json_t *array = json_array();
	if (!st)
		return array;
	for (uint64_t i = 0; i < st->l; i++)
	{
		json_t *token = json_string(st->str[i]->s);
		json_array_object_insert(array, "", token);
	}
	return array;
}

void string_tokens_print(string_tokens *st)
{
	for (uint64_t i = 0; i < st->l; i++)
	{
		glog(L_TRACE, "token[%"PRIu64"]: '%s'\n", i, st->str[i]->s);
	}
}

void string_tokens_free(string_tokens *st)
{
	for (uint64_t i = 0; i < st->l; i++)
	{
		string_free(st->str[i]);
	}
	free(st->str);
	free(st);
}

int match_mapper_compare(const void* arg, const void* obj)
{
		char *s1 = (char*)arg;
		char *s2 = ((match_string*)obj)->s;
		return strcmp(s1, s2);
}

// return 0 if not matched
// return 1 if matched
// return 2 if matching all
int8_t match_mapper(match_rules *mrules, char *str, size_t size, char *name)
{
	int64_t n = alligator_ht_count(mrules->hash);
	if ((!n) && (!mrules->head))
	{
		return 2;
	}

	match_string *ms = alligator_ht_search(mrules->hash, match_mapper_compare, str, tommy_strhash_u32(0, str));
	if (ms)
	{
		++ms->count;
		return 1;
	}

	regex_list *node = mrules->head;
	while (node)
	{
		int str_vector[3];
		/* Prefer plain pcre_exec for portability (JIT isn't guaranteed). */
		int pcreExecRet = pcre_exec(node->re_compiled, node->pcre_extra, str, (int)size, 0, 0, str_vector, 3);

		if (pcreExecRet < 0)
			node = node->next;
		else
		{
			++node->count;
			return 1;
		}
	}

	return 0;
}

void match_push(match_rules *mrules, char *str, size_t len)
{
	if(*str == '/')
	{	// chained regex
		if (len < 3)
		{
			glog(L_ERROR, "ERROR: invalid regex match rule (too short): '%.*s'\n",
			     (int)(len > 64 ? 64 : len), str);
			return;
		}
		size_t interior_len = len - 2;
		char *strnormalized = malloc(interior_len + 1);
		if (!strnormalized)
			return;
		memcpy(strnormalized, str + 1, interior_len);
		strnormalized[interior_len] = '\0';
		const char *pcreErrorStr;
		int pcreErrorOffset;
		regex_list *node = malloc(sizeof(regex_list));
		if (!node) {
			free(strnormalized);
			return;
		}
		node->next = NULL;
		node->jstack = pcre_jit_stack_alloc(1000,10000);
		node->re_compiled = pcre_compile(strnormalized, 0, &pcreErrorStr, &pcreErrorOffset, NULL);
		if(!node->re_compiled)
		{
			glog(L_ERROR, "ERROR: Could not compile '%s': %s\n", strnormalized, pcreErrorStr);
			pcre_jit_stack_free(node->jstack);
			free(strnormalized);
			free(node);
			return;
		}

		node->pcre_extra = pcre_study(node->re_compiled, PCRE_STUDY_JIT_COMPILE, &pcreErrorStr);
		if(pcreErrorStr)
		{
			glog(L_ERROR, "ERROR: Could not study '%s': %s\n", strnormalized, pcreErrorStr);
			pcre_jit_stack_free(node->jstack);
			pcre_free(node->re_compiled);
			free(strnormalized);
			free(node);
			return;
		}

		node->name = strdup(strnormalized);
		free(strnormalized);
		if (!node->name)
		{
			pcre_jit_stack_free(node->jstack);
			if (node->pcre_extra)
				pcre_free_study(node->pcre_extra);
			pcre_free(node->re_compiled);
			free(node);
			return;
		}
		metric_name_normalizer(node->name, strlen(node->name));

		if (mrules->tail && mrules->head)
		{
			mrules->tail->next = node;
			mrules->tail = node;
		}
		else
		{
			mrules->head = mrules->tail = node;
		}
	}
	else
	{
		// hash string
		match_string *ms = malloc(sizeof(*ms));
		ms->s = strndup(str, len);
		alligator_ht_insert(mrules->hash, &(ms->node), ms, tommy_strhash_u32(0, ms->s));
	}
}

void match_del(match_rules *mrules, char *str, size_t len)
{
	if(*str == '/')
	{	// chained regex
	}
	else
	{
		// hash string
		uint32_t str_hash = tommy_strhash_u32(0, str);
		match_string *ms = alligator_ht_search(mrules->hash, match_mapper_compare, str, str_hash);
		alligator_ht_remove_existing(mrules->hash, &(ms->node));

		free(ms->s);
		free(ms);
	}
}

void match_foreach(void *arg)
{
	match_string *ms = arg;
	free(ms->s);
	free(ms);
}

void match_free(match_rules *mrules)
{
	alligator_ht_foreach(mrules->hash, match_foreach);

	regex_list *node = mrules->head;
	while (node != mrules->tail)
	{
		free(node->name);
		regex_list *prev = node;
		node = node->next;
		free(prev);
	}

	alligator_ht_done(mrules->hash);
	free(mrules->hash);
	free(mrules);
}

void plain_parse(char *text, uint64_t size, char *sep, char *nlsep, char *prefix, uint64_t psize, void *arg)
{
	plain_parse_family(text, size, sep, nlsep, prefix, psize, (context_arg *)arg, NULL);
}

void plain_parse_family(char *text, uint64_t size, char *sep, char *nlsep, char *prefix, uint64_t psize, context_arg *carg, plain_parse_family_cb family_cb)
{
	if (!text)
		return;

	char *tmp = text;
	uint64_t next;
	char metric_name[PLAIN_METRIC_SIZE];
	uint64_t copysize;

	strlcpy(metric_name, prefix, psize+1);

	uint64_t i = 1000;
	char *prev = NULL;
	for (; (tmp-text) < size && i--; tmp += next)
	{
		if (prev == tmp)
			break;

		tmp += strspn(tmp, nlsep);
		next = strcspn(tmp, sep);

		{
			size_t name_room = sizeof(metric_name) > psize ? sizeof(metric_name) - psize : 0;
			size_t name_copy = 0;
			int name_ok = 0;

			if (name_room > 0) {
				name_copy = next < name_room ? next : name_room - 1;
				name_ok = next < name_room;
			}

			memcpy(metric_name + psize, tmp, name_copy);
			metric_name[psize + name_copy] = 0;
			copysize = name_copy;
			metric_name_normalizer(metric_name+psize, copysize);

			tmp += next;
			tmp += strspn(tmp, sep);

			next = strcspn(tmp, nlsep);
			copysize = next > PLAIN_METRIC_SIZE ? PLAIN_METRIC_SIZE : next;

			int rc = metric_value_validator(tmp, copysize);
			if (name_ok && rc == DATATYPE_INT)
			{
				int64_t val = strtoll(tmp, NULL, 10);
				if (family_cb)
					family_cb(carg, metric_name, sizeof(metric_name));
				metric_add_auto(metric_name, &val, rc, carg);
			}
			else if (name_ok && rc == DATATYPE_UINT)
			{
				uint64_t val = strtoull(tmp, NULL, 10);
				if (family_cb)
					family_cb(carg, metric_name, sizeof(metric_name));
				metric_add_auto(metric_name, &val, rc, carg);
			}
			else if (name_ok && rc == DATATYPE_DOUBLE)
			{
				double val = strtod(tmp, NULL);
				if (family_cb)
					family_cb(carg, metric_name, sizeof(metric_name));
				metric_add_auto(metric_name, &val, rc, carg);
			}
		}
		prev = tmp;
	}
}

string* get_file_content(char *file, uint8_t error_logging)
{
	FILE *fd = fopen(file, "r");
	if (!fd)
	{
		if (error_logging)
		{
			glog(L_ERROR, "Open config file failed: %s: %s\n", file, strerror(errno));
		}
		return 0;
	}

	fseek(fd, 0, SEEK_END);
	int64_t fdsize = ftell(fd);
	if (fdsize < 0)
	{
		fclose(fd);
		return 0;
	}
	rewind(fd);

	char *buf = malloc((size_t)fdsize + 1);
	if (!buf)
	{
		fclose(fd);
		return 0;
	}
	size_t rc = fread(buf, 1, (size_t)fdsize, fd);
	buf[rc] = 0;

	string *str = string_init_add(buf, rc, (size_t)fdsize);
	if (!str)
	{
		free(buf);
		fclose(fd);
		return 0;
	}

	fclose(fd);

	return str;
}

void to_lower_s(char *s, size_t l)
{
	for ( ; *s; ++s, --l) *s = tolower(*s);
}

void to_lower_before(char *s, char *before)
{
	to_lower_s(s, strcspn(s, before));
}

char *trim_whitespaces(char *str)
{
	char *end;

	while(isspace((unsigned char)*str)) str++;

	if(*str == 0)
	  return str;

	end = str + strlen(str) - 1;
	while(end > str && isspace((unsigned char)*end)) end--;

	end[1] = '\0';

	return str;
}

char *normalize_spaces(char *str)
{
	char *read = str;
	char *write = str;
	int space = 1;

	while (*read) {
		if (isspace((unsigned char)*read)) {
			if (!space) {
				*write++ = ' ';
				space = 1;
			}
			++read;
		} else {
			*write++ = *read++;
			space = 0;
		}
	}
	if (write > str && write[-1] == ' ')
		--write;
	*write = '\0';
	return str;
}

uint128_t to_uint128(char data[]) {
	char kvalue[16] = { 0 };
	memcpy(kvalue, data, 16);
	uint128_t *kdvalue = (uint128_t*)kvalue;
	return *kdvalue;
}

uint64_t to_uint64(char data[]) {
	char kvalue[8] = { 0 };
	memcpy(kvalue, data, 8);
	uint64_t *kdvalue = (uint64_t*)kvalue;
	return *kdvalue;
}

uint64_t to_uint64_swap(char data[]) {
	char kvalue[8] = { 0 };
	memcpy(kvalue, data, 8);
	uint64_t *kdvalue = (uint64_t*)kvalue;
	uint64_t swapvalue = bswap_64(*kdvalue);
	return swapvalue;
}

uint16_t to_uint16(char data[]) {
	char kvalue[2] = { 0 };
	memcpy(kvalue, data, 2);
	uint16_t *kdvalue = (uint16_t*)kvalue;
	return *kdvalue;
}

uint16_t to_uint16_swap(char data[]) {
	char kvalue[2] = { 0 };
	memcpy(kvalue, data, 2);
	uint16_t *kdvalue = (uint16_t*)kvalue;
	uint16_t swapvalue = bswap_16(*kdvalue);
	return swapvalue;
}

uint32_t to_uint32(char data[]) {
	char kvalue[4] = { 0 };
	memcpy(kvalue, data, 4);
	uint32_t *kdvalue = (uint32_t*)kvalue;
	return *kdvalue;
}

uint32_t to_uint32_swap(char data[]) {
	char kvalue[4] = { 0 };
	memcpy(kvalue, data, 4);
	uint32_t *kdvalue = (uint32_t*)kvalue;
	uint32_t swapvalue = bswap_32(*kdvalue);
	return swapvalue;
}
