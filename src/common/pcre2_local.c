#include "pcre2_local.h"
#include <stdlib.h>
#include <string.h>

pcre2_code *pcre2_local_compile(const char *pattern, uint32_t options, int jit,
                                char *errbuf, PCRE2_SIZE errbufsize,
                                PCRE2_SIZE *erroffset, int *jit_active)
{
    if (jit_active)
        *jit_active = 0;

    int errcode = 0;
    PCRE2_SIZE err_off = 0;
    /* A NULL pattern is normalized to the empty pattern rather than left to
     * undefined behaviour; callers that treat an empty pattern as invalid
     * reject it before compiling. */
    pcre2_code *code = pcre2_compile((PCRE2_SPTR)(pattern ? pattern : ""),
                                     PCRE2_ZERO_TERMINATED, options,
                                     &errcode, &err_off, NULL);
    if (!code)
    {
        if (errbuf && errbufsize)
        {
            PCRE2_UCHAR8 msg[256];
            pcre2_get_error_message(errcode, msg, sizeof(msg));
            size_t n = strlen((const char *)msg);
            if (n >= errbufsize)
                n = errbufsize - 1;
            memcpy(errbuf, msg, n);
            errbuf[n] = '\0';
        }
        if (erroffset)
            *erroffset = err_off;
        return NULL;
    }

    int jit_ok = 0;
    if (jit)
        jit_ok = pcre2_local_jit(code);
    if (jit_active)
        *jit_active = jit_ok;

    return code;
}

int pcre2_local_jit(pcre2_code *code)
{
    if (!code)
        return 0;
    /* pcre2_jit_compile() returns a negative error (including
     * PCRE2_ERROR_BADOPTION on a library built without JIT support) when
     * the pattern cannot be JIT-compiled; callers fall back to the
     * interpreter. */
    return pcre2_jit_compile(code, PCRE2_JIT_COMPLETE) == 0 ? 1 : 0;
}

pcre2_match_data *pcre2_local_match_data(const pcre2_code *code)
{
    if (!code)
        return NULL;
    return pcre2_match_data_create_from_pattern(code, NULL);
}

pcre2_match_context *pcre2_local_match_context(void)
{
    return pcre2_match_context_create(NULL);
}

void pcre2_local_match_context_set_limit(pcre2_match_context *mctx, PCRE2_SIZE limit)
{
    if (mctx)
        pcre2_set_match_limit(mctx, limit);
}

int pcre2_local_match(const pcre2_code *code, pcre2_match_data *md,
                      pcre2_match_context *mctx, int use_jit,
                      const char *subject, PCRE2_SIZE length,
                      PCRE2_SIZE start_offset, uint32_t options)
{
    if (use_jit)
        return pcre2_jit_match(code, (PCRE2_SPTR)subject, length,
                               start_offset, options, md, mctx);
    return pcre2_match(code, (PCRE2_SPTR)subject, length,
                       start_offset, options, md, mctx);
}

int pcre2_local_name_to_number(const pcre2_code *code, const char *name)
{
    if (!code || !name)
        return 0;
    /* Unknown names come back as a huge unsigned error value (e.g.
     * PCRE2_ERROR_NOUNIQUESUBSTRING / PCRE2_ERROR_NOSUBSTRING cast to
     * uint32_t); valid group numbers are small and positive. */
    uint32_t n = pcre2_substring_number_from_name(code, (PCRE2_SPTR)name);
    return (int32_t)n < 1 ? 0 : (int)n;
}

int pcre2_local_capture(pcre2_match_data *md, int rc, unsigned number,
                        PCRE2_SIZE *start, PCRE2_SIZE *end)
{
    if (!md || rc <= 0 || number >= (unsigned)rc)
        return -1;
    const PCRE2_SIZE *ov = pcre2_get_ovector_pointer(md);
    PCRE2_SIZE s = ov[2 * number];
    PCRE2_SIZE e = ov[2 * number + 1];
    if (s == PCRE2_UNSET)
        return 0;
    if (start)
        *start = s;
    if (end)
        *end = e;
    return 1;
}

const PCRE2_SIZE *pcre2_local_get_ovector_pointer(pcre2_match_data *md)
{
    return md ? pcre2_get_ovector_pointer(md) : NULL;
}

void pcre2_local_code_free(pcre2_code *code)
{
    pcre2_code_free(code);
}

void pcre2_local_match_data_free(pcre2_match_data *md)
{
    pcre2_match_data_free(md);
}

void pcre2_local_match_context_free(pcre2_match_context *mctx)
{
    pcre2_match_context_free(mctx);
}