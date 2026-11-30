#include "common/numeric.h"

#include <errno.h>
#include <inttypes.h>
#include <locale.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__APPLE__) || defined(__FreeBSD__)
#include <xlocale.h>
#endif

static locale_t metric_c_locale;
static pthread_once_t metric_c_locale_once = PTHREAD_ONCE_INIT;

static void metric_c_locale_init(void)
{
	metric_c_locale = newlocale(LC_NUMERIC_MASK, "C", (locale_t)0);
}

static int metric_ascii_ieq(const char *s, size_t len, const char *lit)
{
	size_t i;
	size_t litlen = strlen(lit);
	if (len != litlen)
		return 0;
	for (i = 0; i < len; i++)
	{
		char a = s[i];
		char b = lit[i];
		if (a >= 'A' && a <= 'Z')
			a = (char)(a - 'A' + 'a');
		if (a != b)
			return 0;
	}
	return 1;
}

/* Parse a float with the C locale and require the whole token to be
   consumed. */
static int metric_parse_double(const char *s, size_t len, double *out)
{
	char tmp[METRIC_NUMBER_MAX_TEXT + 1];
	char *end = NULL;
	double v;

	if (len == 0 || len > METRIC_NUMBER_MAX_TEXT)
		return 0;
	memcpy(tmp, s, len);
	tmp[len] = 0;

	pthread_once(&metric_c_locale_once, metric_c_locale_init);
	errno = 0;
	/* uselocale() is portable across glibc/musl/macOS/BSD, while strtod_l()
	   is only declared with _GNU_SOURCE on glibc. Both are equivalent here
	   because the locale is installed on the current thread for the call. */
	if (metric_c_locale)
	{
		locale_t old = uselocale(metric_c_locale);
		v = strtod(tmp, &end);
		uselocale(old);
	}
	else
		v = strtod(tmp, &end);

	if (end != tmp + len)
		return 0;
	/* Overflow to infinity from a finite literal is a range error, not a
       valid +Inf spelling. Underflow is fine (it yields 0 or a subnormal). */
	if (errno == ERANGE && isinf(v))
		return 0;
	*out = v;
	return 1;
}

int metric_number_parse(const char *s, size_t len, metric_number *out)
{
	size_t i = 0;
	int negative = 0;
	int is_float = 0;

	if (!out)
		return 0;
	out->kind = METRIC_NUMBER_INVALID;

	if (!s || !len)
		return 0;
	if (len > METRIC_NUMBER_MAX_TEXT)
		return 0;

	if (metric_ascii_ieq(s, len, "nan") || metric_ascii_ieq(s, len, "+nan") ||
	    metric_ascii_ieq(s, len, "-nan"))
	{
		out->kind = METRIC_NUMBER_DOUBLE;
		out->d = NAN;
		return 1;
	}
	if (metric_ascii_ieq(s, len, "inf") || metric_ascii_ieq(s, len, "+inf") ||
	    metric_ascii_ieq(s, len, "infinity") || metric_ascii_ieq(s, len, "+infinity"))
	{
		out->kind = METRIC_NUMBER_DOUBLE;
		out->d = INFINITY;
		return 1;
	}
	if (metric_ascii_ieq(s, len, "-inf") || metric_ascii_ieq(s, len, "-infinity"))
	{
		out->kind = METRIC_NUMBER_DOUBLE;
		out->d = -INFINITY;
		return 1;
	}

	if (s[i] == '+' || s[i] == '-')
	{
		negative = s[i] == '-';
		i++;
		if (i == len)
			return 0;
	}

	if (s[i] >= '0' && s[i] <= '9')
	{
		size_t digits_start = i;

		while (i < len && s[i] >= '0' && s[i] <= '9')
		{
			i++;
		}

		if (i == len)
		{
			/* Pure integer: accumulate with explicit overflow checks. */
			uint64_t mag = 0;
			size_t k;
			int overflow = 0;

			for (k = digits_start; k < len; k++)
			{
				unsigned d = (unsigned)(s[k] - '0');
				if (mag > (UINT64_MAX - d) / 10)
				{
					overflow = 1;
					break;
				}
				mag = mag * 10 + d;
			}
			if (overflow)
				return 0;
			if (negative)
			{
				if (mag > (uint64_t)INT64_MAX + 1ULL)
					return 0;
				if (mag == 0)
				{
					/* Preserve the sign of negative zero; it is a distinct
					   IEEE-754 value that an int64 cannot represent. */
					out->kind = METRIC_NUMBER_DOUBLE;
					out->d = -0.0;
					return 1;
				}
				out->kind = METRIC_NUMBER_INT;
				/* Two's complement conversion of INT64_MIN is exact. */
				out->i = (mag == (uint64_t)INT64_MAX + 1ULL)
				             ? INT64_MIN
				             : -(int64_t)mag;
			}
			else if (mag <= (uint64_t)INT64_MAX)
			{
				out->kind = METRIC_NUMBER_INT;
				out->i = (int64_t)mag;
			}
			else
			{
				out->kind = METRIC_NUMBER_UINT;
				out->u = mag;
			}
			return 1;
		}

		/* Otherwise it must contain a fraction or exponent. */
		is_float = 1;
		if (s[i] == '.')
		{
			i++;
			/* Prometheus (Go ParseFloat) accepts "1." and "1.e3"; only the
			   combined token must contain a digit, and it already does before
			   the dot. */
			while (i < len && s[i] >= '0' && s[i] <= '9')
				i++;
			if (i < len && (s[i] == 'e' || s[i] == 'E'))
				is_float = 1;
			else if (i != len)
				return 0;
		}
		if (i < len && (s[i] == 'e' || s[i] == 'E'))
		{
			i++;
			if (i < len && (s[i] == '+' || s[i] == '-'))
				i++;
			if (i == len || !(s[i] >= '0' && s[i] <= '9'))
				return 0;
			while (i < len && s[i] >= '0' && s[i] <= '9')
				i++;
		}
		if (i != len)
			return 0;
		if (is_float)
		{
			double v;
			if (!metric_parse_double(s, len, &v))
				return 0;
			out->kind = METRIC_NUMBER_DOUBLE;
			out->d = v;
			return 1;
		}
	}

	/* Forms that start with '.', e.g. ".5", "-.5e3". */
	if (s[i] == '.')
	{
		double v;
		if (!metric_parse_double(s, len, &v))
			return 0;
		out->kind = METRIC_NUMBER_DOUBLE;
		out->d = v;
		return 1;
	}

	return 0;
}

int metric_number_parse_cstr(const char *s, metric_number *out)
{
	return s ? metric_number_parse(s, strlen(s), out) : 0;
}

int8_t metric_number_datatype(const metric_number *n)
{
	if (!n)
		return METRIC_NUMBER_DATATYPE_DOUBLE;
	switch (n->kind)
	{
	case METRIC_NUMBER_INT:
		return METRIC_NUMBER_DATATYPE_INT;
	case METRIC_NUMBER_UINT:
		return METRIC_NUMBER_DATATYPE_UINT;
	case METRIC_NUMBER_DOUBLE:
		return METRIC_NUMBER_DATATYPE_DOUBLE;
	default:
		return METRIC_NUMBER_DATATYPE_DOUBLE;
	}
}

double metric_number_to_double(const metric_number *n)
{
	if (!n)
		return 0.0;
	switch (n->kind)
	{
	case METRIC_NUMBER_INT:
		return (double)n->i;
	case METRIC_NUMBER_UINT:
		return (double)n->u;
	case METRIC_NUMBER_DOUBLE:
		return n->d;
	default:
		return 0.0;
	}
}

int64_t metric_number_to_int64(const metric_number *n, int *ok)
{
	if (ok)
		*ok = 1;
	if (!n)
	{
		if (ok)
			*ok = 0;
		return 0;
	}
	switch (n->kind)
	{
	case METRIC_NUMBER_INT:
		return n->i;
	case METRIC_NUMBER_UINT:
		if (n->u > (uint64_t)INT64_MAX)
		{
			if (ok)
				*ok = 0;
			return 0;
		}
		return (int64_t)n->u;
	case METRIC_NUMBER_DOUBLE:
		/* (double)INT64_MAX rounds up to 2^63, which is not representable;
		   compare against the exact power-of-two bound instead. */
		if (!isfinite(n->d) || n->d < -9223372036854775808.0 || n->d >= 9223372036854775808.0)
		{
			if (ok)
				*ok = 0;
			return 0;
		}
		return (int64_t)n->d;
	default:
		if (ok)
			*ok = 0;
		return 0;
	}
}

uint64_t metric_number_to_uint64(const metric_number *n, int *ok)
{
	if (ok)
		*ok = 1;
	if (!n)
	{
		if (ok)
			*ok = 0;
		return 0;
	}
	switch (n->kind)
	{
	case METRIC_NUMBER_UINT:
		return n->u;
	case METRIC_NUMBER_INT:
		if (n->i < 0)
		{
			if (ok)
				*ok = 0;
			return 0;
		}
		return (uint64_t)n->i;
	case METRIC_NUMBER_DOUBLE:
		/* (double)UINT64_MAX rounds up to 2^64, which is not representable. */
		if (!isfinite(n->d) || n->d < 0.0 || n->d >= 18446744073709551616.0)
		{
			if (ok)
				*ok = 0;
			return 0;
		}
		return (uint64_t)n->d;
	default:
		if (ok)
			*ok = 0;
		return 0;
	}
}

size_t metric_double_format(char *buf, size_t cap, double d)
{
	int n;

	if (!buf || cap == 0)
		return 0;

	if (isnan(d))
	{
		n = snprintf(buf, cap, "NaN");
		return n > 0 ? (size_t)n : 0;
	}
	if (isinf(d))
	{
		n = snprintf(buf, cap, d < 0 ? "-Inf" : "+Inf");
		return n > 0 ? (size_t)n : 0;
	}
	if (d == 0.0)
	{
		/* Preserve the sign of zero: -0 is a distinct IEEE-754 value. */
		n = snprintf(buf, cap, signbit(d) ? "-0" : "0");
		return n > 0 ? (size_t)n : 0;
	}

	/* Always format under the C locale: the process locale may change at
	   runtime and must never leak into metric exposition. */
	pthread_once(&metric_c_locale_once, metric_c_locale_init);
	if (metric_c_locale)
	{
		locale_t old = uselocale(metric_c_locale);
		n = snprintf(buf, cap, "%.17g", d);
		uselocale(old);
	}
	else
		n = snprintf(buf, cap, "%.17g", d);

	if (n <= 0)
		return 0;

	/* Defensive: if some locale slipped through, normalise the separator. */
	{
		const char *dp = localeconv() ? localeconv()->decimal_point : ".";
		if (dp && strcmp(dp, "."))
		{
			char *p = strstr(buf, dp);
			if (p)
			{
				size_t dplen = strlen(dp);
				size_t tail = strlen(p + dplen);
				memmove(p + 1, p + dplen, tail + 1);
				*p = '.';
				/* The multibyte separator shrank the string. */
				n = (int)strlen(buf);
			}
		}
	}
	return (size_t)n;
}

size_t metric_int_format(char *buf, size_t cap, int64_t v)
{
	int n;
	if (!buf || cap == 0)
		return 0;
	n = snprintf(buf, cap, "%" PRId64, v);
	return n > 0 ? (size_t)n : 0;
}

size_t metric_uint_format(char *buf, size_t cap, uint64_t v)
{
	int n;
	if (!buf || cap == 0)
		return 0;
	n = snprintf(buf, cap, "%" PRIu64, v);
	return n > 0 ? (size_t)n : 0;
}

size_t metric_number_format(char *buf, size_t cap, const metric_number *n)
{
	if (!n)
		return 0;
	switch (n->kind)
	{
	case METRIC_NUMBER_INT:
		return metric_int_format(buf, cap, n->i);
	case METRIC_NUMBER_UINT:
		return metric_uint_format(buf, cap, n->u);
	case METRIC_NUMBER_DOUBLE:
		return metric_double_format(buf, cap, n->d);
	default:
		return 0;
	}
}

size_t metric_timestamp_format(char *buf, size_t cap, int64_t ts_ms, int openmetrics)
{
	char sign[2] = { 0, 0 };
	uint64_t mag;
	uint64_t sec;
	uint64_t frac;
	int n;

	if (!buf || cap == 0)
		return 0;
	if (!openmetrics)
		return metric_int_format(buf, cap, ts_ms);

	/* Integer-only conversion: no locale, no floating-point rounding. */
	if (ts_ms < 0)
	{
		sign[0] = '-';
		mag = (uint64_t)(-(ts_ms + 1)) + 1ULL;
	}
	else
		mag = (uint64_t)ts_ms;
	sec = mag / 1000ULL;
	frac = mag % 1000ULL;
	n = snprintf(buf, cap, "%s%" PRIu64 ".%03" PRIu64, sign, sec, frac);
	return n > 0 ? (size_t)n : 0;
}

int metric_double_is_special(double d)
{
	return isnan(d) || isinf(d);
}

int metric_double_equal(double a, double b)
{
	if (isnan(a) && isnan(b))
		return 1;
	if (a == b)
	{
		/* Distinguish +0 from -0 so round-trip tests catch sign loss. */
		if (a == 0.0)
			return signbit(a) == signbit(b);
		return 1;
	}
	return 0;
}
