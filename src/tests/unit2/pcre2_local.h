#include "common/pcre2_local.h"
#include <string.h>

/*
 * Shared PCRE2 helper coverage required by the PCRE2 migration plan:
 * compile-failure diagnostics, match/nomatch, named captures, unset
 * captures, explicit-length matching with embedded NUL bytes, and the
 * named-group table layout (2-byte big-endian group number + NUL-terminated
 * name) that the grok and bpf label walks decode.
 */

static void test_pcre2_local_helpers(void)
{
	char errbuf[256];
	PCRE2_SIZE erroff = 0;
	int jit_active = 1;

	/* Compile failure: NULL code, errbuf filled, jit reported off. */
	errbuf[0] = 'x';
	pcre2_code *bad = pcre2_local_compile("(unclosed", 0, 1, errbuf, sizeof(errbuf),
					      &erroff, &jit_active);
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, bad);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, errbuf[0] != '\0');
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, jit_active);

	/* A NULL pattern compiles as the empty pattern, not undefined behaviour. */
	pcre2_code *empty_re = pcre2_local_compile(NULL, 0, 0, errbuf, sizeof(errbuf), NULL, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, empty_re);
	pcre2_match_data *empty_md = pcre2_local_match_data(empty_re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, empty_md);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_match(empty_re, empty_md, NULL, 0, "", 0, 0, 0) >= 0);
	pcre2_local_match_data_free(empty_md);
	pcre2_local_code_free(empty_re);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pcre2_local_jit(NULL));
	assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, pcre2_local_get_ovector_pointer(NULL));

	/* match / nomatch; the JIT flag comes from the compile step so the
	 * test also passes on libraries built without JIT support. */
	pcre2_code *re = pcre2_local_compile("(\\d+)-([a-z]+)", 0, 1, errbuf, sizeof(errbuf),
					     NULL, &jit_active);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, re);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, jit_active == 0 || jit_active == 1);
	pcre2_match_data *md = pcre2_local_match_data(re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, md);

	const char *line = "123-abc";
	int rc = pcre2_local_match(re, md, NULL, jit_active, line, strlen(line), 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rc == 3);
	/* The interpreter path must work regardless of JIT availability. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_match(re, md, NULL, 0, line, strlen(line), 0, 0) == 3);

	const char *nomatch = "xyz";
	rc = pcre2_local_match(re, md, NULL, jit_active, nomatch, strlen(nomatch), 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PCRE2_ERROR_NOMATCH, rc);

	/* Named capture: group lookup plus slice extraction. */
	int num = pcre2_local_name_to_number(re, NULL);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, num);
	pcre2_code *named_re = pcre2_local_compile("(?<client>\\d+\\.\\d+\\.\\d+\\.\\d+)", 0, 0,
						   errbuf, sizeof(errbuf), NULL, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, named_re);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			 pcre2_local_name_to_number(named_re, "missing"));
	pcre2_match_data *named_md = pcre2_local_match_data(named_re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, named_md);
	const char *ip_line = "host 10.0.0.1 done";
	rc = pcre2_local_match(named_re, named_md, NULL, 0, ip_line, strlen(ip_line), 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rc > 0);
	int client = pcre2_local_name_to_number(named_re, "client");
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, client >= 1);
	PCRE2_SIZE beg = 0, end = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_capture(named_md, rc, (unsigned)client, &beg, &end) == 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 beg == 5 && end == 13 && !memcmp(ip_line + beg, "10.0.0.1", 8));
	pcre2_local_match_data_free(named_md);
	pcre2_local_code_free(named_re);

	/* Unset capture: an alternation branch that did not participate. */
	pcre2_code *alt_re = pcre2_local_compile("(a)|(b)", 0, 0, errbuf, sizeof(errbuf), NULL, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, alt_re);
	pcre2_match_data *alt_md = pcre2_local_match_data(alt_re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, alt_md);
	rc = pcre2_local_match(alt_re, alt_md, NULL, 0, "b", 1, 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 3, rc);
	beg = 1;
	end = 1;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			 pcre2_local_capture(alt_md, rc, 1, &beg, &end));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_capture(alt_md, rc, 2, &beg, &end) == 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, beg == 0 && end == 1);
	/* Out-of-range group number, NULL match data, non-positive rc. */
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
			 pcre2_local_capture(alt_md, rc, (unsigned)rc, NULL, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
			 pcre2_local_capture(NULL, rc, 1, NULL, NULL));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, -1,
			 pcre2_local_capture(alt_md, 0, 1, NULL, NULL));
	pcre2_local_match_data_free(alt_md);
	pcre2_local_code_free(alt_re);
	pcre2_local_match_data_free(md);
	pcre2_local_code_free(re);

	/* Explicit length beats NUL termination: "bb" must match inside
	 * "aa\0bb" when the full 5-byte length is passed, and must not match
	 * when the subject is cut at the embedded NUL. */
	char nul_subject[6] = { 'a', 'a', 0, 'b', 'b', 0 };
	pcre2_code *nul_re = pcre2_local_compile("bb", 0, 0, errbuf, sizeof(errbuf), NULL, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nul_re);
	pcre2_match_data *nul_md = pcre2_local_match_data(nul_re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nul_md);
	rc = pcre2_local_match(nul_re, nul_md, NULL, 0, nul_subject, 5, 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rc > 0);
	beg = 0;
	end = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_capture(nul_md, rc, 0, &beg, &end) == 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, beg == 3 && end == 5);
	rc = pcre2_local_match(nul_re, nul_md, NULL, 0, nul_subject, 2, 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, PCRE2_ERROR_NOMATCH, rc);
	/* Empty match at the very end of an explicit-length subject still
	 * reports a match (the replace_all / split loops must not advance
	 * past the end on it). */
	pcre2_code *tail_re = pcre2_local_compile("b*", 0, 0, errbuf, sizeof(errbuf), NULL, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tail_re);
	pcre2_match_data *tail_md = pcre2_local_match_data(tail_re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, tail_md);
	rc = pcre2_local_match(tail_re, tail_md, NULL, 0, "ab", 2, 2, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rc > 0);
	const PCRE2_SIZE *tov = pcre2_local_get_ovector_pointer(tail_md);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 tov && tov[0] == 2 && tov[1] == 2);
	pcre2_local_match_data_free(tail_md);
	pcre2_local_code_free(tail_re);
	pcre2_local_match_data_free(nul_md);
	pcre2_local_code_free(nul_re);

	/* Named-group table: NAMEENTRYSIZE stride, 2-byte big-endian group
	 * number, NUL-terminated name — the layout grok.c and bpf_state.c
	 * walk with (entry[0] << 8) | entry[1]. */
	pcre2_code *nt_re = pcre2_local_compile("(?<first>a)(?<second>b)", 0, 0, errbuf,
						sizeof(errbuf), NULL, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nt_re);
	uint32_t namecount = 0, entry_size = 0;
	const unsigned char *nametable = NULL;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			 pcre2_pattern_info(nt_re, PCRE2_INFO_NAMECOUNT, &namecount));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			 pcre2_pattern_info(nt_re, PCRE2_INFO_NAMEENTRYSIZE, &entry_size));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
			 pcre2_pattern_info(nt_re, PCRE2_INFO_NAMETABLE, &nametable));
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, (int)namecount);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, entry_size >= 3);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nametable);
	int seen_first = 0, seen_second = 0;
	for (size_t i = 0; i < namecount; i++)
	{
		const unsigned char *entry = nametable + i * (size_t)entry_size;
		int gnum = (entry[0] << 8) | entry[1];
		const char *gname = (const char *)(entry + 2);
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, gnum >= 1 && gnum <= 2);
		/* The decoded number must agree with the library lookup. */
		assert_equal_int(__FILE__, __FUNCTION__, __LINE__,
				 pcre2_local_name_to_number(nt_re, gname), gnum);
		if (!strcmp(gname, "first"))
			seen_first = gnum;
		if (!strcmp(gname, "second"))
			seen_second = gnum;
	}
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, seen_first > 0 && seen_second > 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, seen_first != seen_second);
	/* The table numbers line up with real captures. */
	pcre2_match_data *nt_md = pcre2_local_match_data(nt_re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, nt_md);
	rc = pcre2_local_match(nt_re, nt_md, NULL, 0, "ab", 2, 0, 0);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, rc > 0);
	beg = 0;
	end = 0;
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_capture(nt_md, rc, (unsigned)seen_first, &beg, &end) == 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, beg == 0 && end == 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_capture(nt_md, rc, (unsigned)seen_second, &beg, &end) == 1);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, beg == 1 && end == 2);
	pcre2_local_match_data_free(nt_md);
	pcre2_local_code_free(nt_re);

	/* Match context helpers: creation, limit setting, NULL tolerance. */
	pcre2_match_context *mctx = pcre2_local_match_context();
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, mctx);
	pcre2_local_match_context_set_limit(mctx, 100000);
	pcre2_local_match_context_set_limit(NULL, 100);
	pcre2_code *ctx_re = pcre2_local_compile("x*", 0, 0, errbuf, sizeof(errbuf), NULL, NULL);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ctx_re);
	pcre2_match_data *ctx_md = pcre2_local_match_data(ctx_re);
	assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, ctx_md);
	assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
			 pcre2_local_match(ctx_re, ctx_md, mctx, 0, "xxx", 3, 0, 0) >= 0);
	pcre2_local_match_data_free(ctx_md);
	pcre2_local_code_free(ctx_re);
	pcre2_local_match_context_free(mctx);
}