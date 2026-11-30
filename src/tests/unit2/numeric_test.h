#pragma once

#include <float.h>
#include <limits.h>
#include <locale.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common/numeric.h"

/*
 * Numeric representation tests: strict parsing, round-trip-safe formatting,
 * integer preservation and locale independence. These exercise the shared
 * primitives used by every ingest / persistence / exposition path.
 */

static void num_assert_parsed(const char *text, metric_number_kind kind, int line)
{
	metric_number n;
	assert_equal_int(__FILE__, __FUNCTION__, line, 1, metric_number_parse_cstr(text, &n));
	assert_equal_int(__FILE__, __FUNCTION__, line, kind, n.kind);
}

static void num_assert_rejected(const char *text, int line)
{
	metric_number n;
	assert_equal_int(__FILE__, __FUNCTION__, line, 0, metric_number_parse_cstr(text, &n));
}

static void num_assert_roundtrip(double v, int line)
{
	char buf[METRIC_NUMBER_MAX_TEXT];
	metric_number n;
	size_t len = metric_double_format(buf, sizeof(buf), v);
	assert_equal_int(__FILE__, __FUNCTION__, line, 1, len > 0);
	assert_equal_int(__FILE__, __FUNCTION__, line, 1, metric_number_parse_cstr(buf, &n));
	/* Integral doubles may format as integer tokens (e.g. 1.0 -> "1"); that
	   is still an exact round-trip. Compare the numeric value. */
	assert_equal_int(__FILE__, __FUNCTION__, line, 1, metric_double_equal(v, metric_number_to_double(&n)));
}

void api_test_numeric_integer_parsing(void)
{
	metric_number n;

	num_assert_parsed("9007199254740993", METRIC_NUMBER_INT, __LINE__);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr("9007199254740993", &n));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.i == 9007199254740993LL);

	num_assert_parsed("9223372036854775807", METRIC_NUMBER_INT, __LINE__);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr("9223372036854775807", &n));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.i == INT64_MAX);

	num_assert_parsed("-9223372036854775808", METRIC_NUMBER_INT, __LINE__);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr("-9223372036854775808", &n));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.i == INT64_MIN);

	/* 2^63 and UINT64_MAX must not be routed through double or int64. */
	num_assert_parsed("9223372036854775808", METRIC_NUMBER_UINT, __LINE__);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr("9223372036854775808", &n));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.u == (uint64_t)INT64_MAX + 1ULL);

	num_assert_parsed("18446744073709551615", METRIC_NUMBER_UINT, __LINE__);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr("18446744073709551615", &n));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.u == UINT64_MAX);

	/* Strict overflow rejection. */
	num_assert_rejected("18446744073709551616", __LINE__);
	num_assert_rejected("-18446744073709551616", __LINE__);
	num_assert_rejected("-9223372036854775809", __LINE__);

	num_assert_parsed("+42", METRIC_NUMBER_INT, __LINE__);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr("+42", &n));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 42, n.i);

	num_assert_parsed("1e3", METRIC_NUMBER_DOUBLE, __LINE__);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr("1e3", &n));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, (int)n.d);

	num_assert_parsed(".5", METRIC_NUMBER_DOUBLE, __LINE__);
	num_assert_parsed("-1.25e-2", METRIC_NUMBER_DOUBLE, __LINE__);
	num_assert_parsed("NaN", METRIC_NUMBER_DOUBLE, __LINE__);
	num_assert_parsed("+Inf", METRIC_NUMBER_DOUBLE, __LINE__);
	num_assert_parsed("-infinity", METRIC_NUMBER_DOUBLE, __LINE__);

	num_assert_rejected("", __LINE__);
	num_assert_rejected("abc", __LINE__);
	num_assert_rejected("1.2.3", __LINE__);
	num_assert_parsed("1.", METRIC_NUMBER_DOUBLE, __LINE__);
	num_assert_parsed("1.e3", METRIC_NUMBER_DOUBLE, __LINE__);
	num_assert_rejected("1e", __LINE__);
	num_assert_rejected("0x10", __LINE__);
	num_assert_rejected("1 ", __LINE__);
	num_assert_rejected("--1", __LINE__);
}

void api_test_numeric_format_roundtrip(void)
{
	double values[] = {
		0.1,
		1.0 / 3.0,
		3.141592653589793,
		1e300,
		-1e-300,
		2.2250738585072014e-308,
		DBL_MAX,
		DBL_MIN,
		123456789012345678.0,
		-9007199254740993.0,
	};
	char buf[METRIC_NUMBER_MAX_TEXT];

	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++)
		num_assert_roundtrip(values[i], __LINE__);

	/* Integral doubles must not lose their value (formatting as "1" is fine). */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_double_format(buf, sizeof(buf), 1.0) == 1 && !strcmp(buf, "1"));

	/* Signed zero must survive. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_double_format(buf, sizeof(buf), -0.0) == 2 && !strcmp(buf, "-0"));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_double_format(buf, sizeof(buf), 0.0) == 1 && !strcmp(buf, "0"));
	{
		metric_number nz;
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			metric_number_parse_cstr("-0", &nz));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, METRIC_NUMBER_DOUBLE, nz.kind);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, signbit(nz.d));
	}

	/* Special values have canonical spellings. */
	metric_double_format(buf, sizeof(buf), NAN);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, !strcmp(buf, "NaN"));
	metric_double_format(buf, sizeof(buf), INFINITY);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, !strcmp(buf, "+Inf"));
	metric_double_format(buf, sizeof(buf), -INFINITY);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, !strcmp(buf, "-Inf"));

	/* Integer formatters round-trip their full range. */
	int64_t iv = INT64_MIN;
	char ibuf[METRIC_NUMBER_MAX_TEXT];
	metric_number chk;
	metric_int_format(ibuf, sizeof(ibuf), iv);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_number_parse_cstr(ibuf, &chk));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, !strcmp(ibuf, "-9223372036854775808"));

	uint64_t uv = UINT64_MAX;
	char ubuf[METRIC_NUMBER_MAX_TEXT];
	metric_uint_format(ubuf, sizeof(ubuf), uv);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, !strcmp(ubuf, "18446744073709551615"));

	/* The double->integer helpers must reject the exact 2^63 / 2^64 bounds,
	   where the rounded (double)INT64_MAX / (double)UINT64_MAX comparisons
	   would otherwise admit an out-of-range cast. */
	{
		metric_number bound;
		int ok = 1;
		bound.kind = METRIC_NUMBER_DOUBLE;
		bound.d = 9223372036854775808.0;
		metric_number_to_int64(&bound, &ok);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ok);
		bound.d = 18446744073709551616.0;
		ok = 1;
		metric_number_to_uint64(&bound, &ok);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, ok);
	}
}

void api_test_numeric_string_and_timestamp_format(void)
{
	char ts[METRIC_NUMBER_MAX_TEXT];

	/* Exposition helpers must not truncate the widest int64/uint64 values
	   (regression: a 20-byte buffer cut UINT64_MAX down to 19 digits). */
	{
		string *s = string_init(8);
		assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, s);
		string_uint(s, UINT64_MAX);
		string_cat(s, " ", 1);
		string_int(s, INT64_MIN);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			strcmp(s->s, "18446744073709551615 -9223372036854775808"));
		string_free(s);
	}

	/* Prometheus text format keeps integer milliseconds. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3,
		(int)metric_timestamp_format(ts, sizeof(ts), 123LL, 0));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strcmp(ts, "123"));

	/* OpenMetrics uses seconds with millisecond precision. */
	metric_timestamp_format(ts, sizeof(ts), 1700000000456LL, 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strcmp(ts, "1700000000.456"));
	metric_timestamp_format(ts, sizeof(ts), -3982045LL, 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strcmp(ts, "-3982.045"));
	metric_timestamp_format(ts, sizeof(ts), 0LL, 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, strcmp(ts, "0.000"));
}

void api_test_numeric_sample_timestamp_semantics(void)
{
	metric_node n;
	int64_t a = 10;
	int64_t b = 20;

	memset(&n, 0, sizeof(n));

	/* First timestamped sample is stored. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_set_ts(&n, DATATYPE_INT, &a, NULL, 60, 1000, 1));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.i == 10);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.sample_ts_set == 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, n.sample_ts_ms);

	/* Older sample is rejected without touching value or timestamp. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
		metric_set_ts(&n, DATATYPE_INT, &b, NULL, 60, 900, 1));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.i == 10);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1000, n.sample_ts_ms);

	/* Equal timestamp is accepted. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_set_ts(&n, DATATYPE_INT, &b, NULL, 60, 1000, 1));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.i == 20);

	/* A timestamp-less update clears the stored sample timestamp. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
		metric_set_ts(&n, DATATYPE_INT, &a, NULL, 60, 0, 0));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, n.i == 10);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, n.sample_ts_set);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, n.sample_ts_ms);
}

void api_test_numeric_locale_independent(void)
{
	char *saved = setlocale(LC_NUMERIC, NULL);
	char saved_copy[64];
	char buf[METRIC_NUMBER_MAX_TEXT];
	metric_number n;

	if (saved)
	{
		strncpy(saved_copy, saved, sizeof(saved_copy) - 1);
		saved_copy[sizeof(saved_copy) - 1] = '\0';
	}
	else
		saved_copy[0] = '\0';

	if (setlocale(LC_NUMERIC, "de_DE.UTF-8") || setlocale(LC_NUMERIC, "de_DE"))
	{
		metric_double_format(buf, sizeof(buf), 1.5);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, !strcmp(buf, "1.5"));
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			metric_number_parse_cstr("2,5", &n) == 0);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			metric_number_parse_cstr("2.5", &n) == 1);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			metric_double_equal(n.d, 2.5));
	}

	setlocale(LC_NUMERIC, saved_copy[0] ? saved_copy : "C");
}

void api_test_persistence_exact_and_restore(void)
{
	char dir_template[] = "/tmp/alligator-ut-persist-XXXXXX";
	char *dir = mkdtemp(dir_template);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, dir);

	char *old_dir = ac->persistence_dir;
	ac->persistence_dir = dir;
	persistence_promql_apply(NULL);
	insert_namespace("ut_persist_exact", 0, UINT64_MAX);
	insert_namespace("ut_restore_exact", 0, UINT64_MAX);

	context_arg carg;
	memset(&carg, 0, sizeof(carg));
	carg.namespace = "ut_persist_exact";
	carg.ttl = -1;
	carg.curr_ttl = 3600;

	int64_t iv = INT64_MAX;
	uint64_t uv = UINT64_MAX;
	double dv = 0.1;
	double dnan = NAN;
	int64_t ts = 1700000000123LL;

	metric_add_ttl_ts("ut_persist_int", NULL, &iv, DATATYPE_INT, &carg, NULL, -1, 0, 0);
	metric_add_ttl_ts("ut_persist_uint", NULL, &uv, DATATYPE_UINT, &carg, NULL, -1, 0, 0);
	metric_add_ttl_ts("ut_persist_double", NULL, &dv, DATATYPE_DOUBLE, &carg, NULL, -1, ts, 1);
	metric_add_ttl_ts("ut_persist_nan", NULL, &dnan, DATATYPE_DOUBLE, &carg, NULL, -1, 0, 0);
	namespace_metric_family_set("ut_persist_exact", NULL, "ut_persist_int", METRIC_TYPE_GAUGE, "exact help");

	metric_dump(1);

	char path[512];
	snprintf(path, sizeof(path), "%s/metric_dump", dir);
	FILE *fd = fopen(path, "rb");
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, fd);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, fseek(fd, 0, SEEK_END));
	long fsize = ftell(fd);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, fsize > 0);
	rewind(fd);
	char *body = calloc(1, (size_t)fsize + 1);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, body);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, (int)fsize, (int)fread(body, 1, (size_t)fsize, fd));
	fclose(fd);

	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"version\":2"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"value_exact\":\"9223372036854775807\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"value_exact\":\"18446744073709551615\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"value_exact\":\"0.10000000000000001\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"value_exact\":\"NaN\""));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"sample_ts\":1700000000123"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"_family\":1"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(body, "\"help\":\"exact help\""));

	free(body);
	unlink(path);
	rmdir(dir);
	ac->persistence_dir = old_dir;

	/* Restore a v2 row (exact value + timestamp) and family metadata. */
	r_time now = setrtime();
	char rows[1024];
	snprintf(rows, sizeof(rows),
		"{\"_meta\":\"alligator_persistence\",\"version\":2}\n"
		"{\"namespace\":\"ut_restore_exact\",\"name\":\"ut_restore_int\",\"type\":2,"
		"\"expire\":%lld,\"labels\":{},\"value_exact\":\"9223372036854775807\","
		"\"sample_ts\":1700000000456,\"sample_ts_set\":1}\n"
		"{\"namespace\":\"ut_restore_exact\",\"name\":\"ut_restore_nan\",\"type\":1,"
		"\"expire\":%lld,\"labels\":{},\"value_exact\":\"NaN\","
		"\"sample_ts\":0,\"sample_ts_set\":0}\n"
		"{\"_family\":1,\"namespace\":\"ut_restore_exact\",\"name\":\"ut_restore_int\","
		"\"type\":3,\"help\":\"restored help\"}\n",
		(long long)(now.sec + 3600), (long long)(now.sec + 3600));

	restore_callback(rows, strlen(rows), NULL);

	string *out = string_init(4096);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, out);
	metric_str_build("ut_restore_exact", out, 1, NULL);

	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
		strstr(out->s, "ut_restore_int 9223372036854775807 1700000000.456"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "ut_restore_nan NaN"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "# HELP ut_restore_int restored help"));
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, strstr(out->s, "# TYPE ut_restore_int gauge"));

	string_free(out);
}
