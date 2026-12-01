#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * Centralised numeric parsing/formatting for every metric ingest, persistence
 * and exposition path.
 *
 * Rules:
 *  - decimal separator is always '.' (process locale must not leak into
 *    Prometheus exposition);
 *  - integral tokens never go through double;
 *  - +/-Inf and NaN are first-class values;
 *  - malformed input is rejected, never coerced to 0.
 */

#define METRIC_NUMBER_MAX_TEXT 64

/* Overflow-checked addition. __builtin_add_overflow() is GCC >= 5 / clang,
   while CentOS 7 still builds with GCC 4.8, where the builtin is just an
   unresolved extern. Both forms return 0 and store the sum on success, and
   non-zero on overflow, matching the builtin's contract. */
#if defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 5)
#define metric_add_overflow_i64(a, b, res) __builtin_add_overflow((a), (b), (res))
#define metric_add_overflow_u64(a, b, res) __builtin_add_overflow((a), (b), (res))
#else
#include <limits.h>

static inline int metric_add_overflow_i64(int64_t a, int64_t b, int64_t *res)
{
	if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
		return 1;
	*res = a + b;
	return 0;
}

static inline int metric_add_overflow_u64(uint64_t a, uint64_t b, uint64_t *res)
{
	*res = a + b;
	return *res < a;
}
#endif

typedef enum metric_number_kind
{
	METRIC_NUMBER_INVALID = 0,
	METRIC_NUMBER_INT = 1,    /* int64_t  */
	METRIC_NUMBER_UINT = 2,   /* uint64_t */
	METRIC_NUMBER_DOUBLE = 3  /* double   */
} metric_number_kind;

typedef struct metric_number
{
	metric_number_kind kind;
	union
	{
		int64_t i;
		uint64_t u;
		double d;
	};
} metric_number;

/* DATATYPE_* mapping (metric/namespace.h). Kept as plain ints to avoid a
   dependency cycle between common/ and metric/. */
#define METRIC_NUMBER_DATATYPE_INT 2
#define METRIC_NUMBER_DATATYPE_UINT 3
#define METRIC_NUMBER_DATATYPE_DOUBLE 1

/* Strict parse of exactly s[0..len). Returns 1 on success, 0 on rejection.
   Accepts: optional sign, decimal integers, decimal/exponent floats, NaN,
   +Inf, -Inf (case-insensitive). Rejects trailing garbage and integers that
   do not fit int64/uint64. */
int metric_number_parse(const char *s, size_t len, metric_number *out);
int metric_number_parse_cstr(const char *s, metric_number *out);

int8_t metric_number_datatype(const metric_number *n);
double metric_number_to_double(const metric_number *n);
int64_t metric_number_to_int64(const metric_number *n, int *ok);
uint64_t metric_number_to_uint64(const metric_number *n, int *ok);

/* Round-trip safe Prometheus/OpenMetrics text for a double: %.17g, with
   NaN/+Inf/-Inf and signed zero handled explicitly. Returns the number of
   bytes written (excluding the NUL). */
size_t metric_double_format(char *buf, size_t cap, double d);
size_t metric_int_format(char *buf, size_t cap, int64_t v);
size_t metric_uint_format(char *buf, size_t cap, uint64_t v);
size_t metric_number_format(char *buf, size_t cap, const metric_number *n);

/* Format a stored sample timestamp for exposition. Prometheus text format
   uses integer milliseconds; OpenMetrics uses seconds (fractional part kept
   to millisecond precision). Returns bytes written excluding the NUL. */
size_t metric_timestamp_format(char *buf, size_t cap, int64_t ts_ms, int openmetrics);

/* Equality that treats NaN as equal to itself (useful for round-trip tests
   and persistence verification). */
int metric_double_equal(double a, double b);
int metric_double_is_special(double d);
