#pragma once
/*
 * Internal PCRE2 8-bit helpers shared by alligator, avrl, and amtail.
 *
 * Thread model (why the API looks like this):
 * - A compiled pcre2_code is read-only after compilation and safe to share
 *   between threads.
 * - pcre2_match_data belongs to one thread. Alligator entrypoints run on
 *   several libuv threads and match the same shared compiled patterns, so
 *   callers create match data per match (or per thread) and never store it
 *   in a shared owner struct.
 * - A read-only pcre2_match_context (no JIT stack assigned) is safe to
 *   share: pcre2_match() and pcre2_jit_match() only read from it.
 * - pcre2_jit_match() without an assigned JIT stack runs on a per-call
 *   machine stack, so JIT matching of a shared pattern is thread-safe
 *   without a shared stack. This is the same behaviour PCRE1 had when no
 *   stack was assigned to pcre_extra.
 */
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#include <stdint.h>

/*
 * Compile the NUL-terminated `pattern` with PCRE2_* `options`. When `jit`
 * is nonzero, JIT compilation (PCRE2_JIT_COMPLETE) is attempted after a
 * successful compile; JIT failure is not fatal and the pattern stays usable
 * through the interpreter. Returns the compiled pattern, or NULL on compile
 * failure. On failure, when `errbuf` is non-NULL it receives the
 * pcre2_get_error_message() text (NUL-terminated, truncated to errbufsize)
 * and, when `erroffset` is non-NULL, it receives the error offset. When
 * `jit_active` is non-NULL it receives 1 if JIT compilation succeeded.
 */
pcre2_code *pcre2_local_compile(const char *pattern, uint32_t options, int jit,
                                char *errbuf, PCRE2_SIZE errbufsize,
                                PCRE2_SIZE *erroffset, int *jit_active);

/*
 * Attempt JIT compilation of an already-compiled pattern. Returns 1 when
 * the pattern has JIT compilation active, 0 otherwise (interpreter
 * fallback). Never fails hard.
 */
int pcre2_local_jit(pcre2_code *code);

/*
 * Match data sized for `code`'s capture count, or NULL on OOM. Belongs to
 * the creating thread; free with pcre2_local_match_data_free().
 */
pcre2_match_data *pcre2_local_match_data(const pcre2_code *code);

/*
 * Empty match context (library defaults), or NULL on OOM. Safe to share
 * between threads while only read from; free with
 * pcre2_local_match_context_free().
 */
pcre2_match_context *pcre2_local_match_context(void);

/* Set the match limit on a context from pcre2_local_match_context(). */
void pcre2_local_match_context_set_limit(pcre2_match_context *mctx, PCRE2_SIZE limit);

/*
 * Match `subject` (exactly `length` bytes; not assumed NUL-terminated)
 * against `code` with match data `md`. When `use_jit` is nonzero the JIT
 * entry point is used; the caller must have compiled the pattern with JIT
 * (see the jit flag stored next to every compiled pattern). `mctx` may be
 * NULL or a shared read-only context. Returns the pcre2_match() result:
 * >0 captured pairs, 0 output buffer too small (cannot happen for match
 * data sized from the pattern), PCRE2_ERROR_NOMATCH, or another negative
 * error code.
 */
int pcre2_local_match(const pcre2_code *code, pcre2_match_data *md,
                      pcre2_match_context *mctx, int use_jit,
                      const char *subject, PCRE2_SIZE length,
                      PCRE2_SIZE start_offset, uint32_t options);

/*
 * Ovector of the last match stored in `md`: pairs (start, end) of PCRE2_SIZE
 * offsets; PCRE2_UNSET marks a group that did not participate in the match.
 * Read-only view, valid until the next match on `md` or free. NULL when `md`
 * is NULL.
 */
const PCRE2_SIZE *pcre2_local_get_ovector_pointer(pcre2_match_data *md);

/*
 * Named-group lookup: the group number (>= 1) of the capturing group named
 * `name`, or 0 when no group has that name.
 */
int pcre2_local_name_to_number(const pcre2_code *code, const char *name);

/*
 * Capture slice for group `number` (1-based) from the last match stored in
 * `md`; `rc` is the pair count that match returned. Returns:
 *  1  the group matched; *start and *end (end exclusive) are written
 *  0  the group is unset (PCRE2_UNSET) within the returned pairs
 * -1  `number` is not within the returned pairs (number >= rc), or bad args
 */
int pcre2_local_capture(pcre2_match_data *md, int rc, unsigned number,
                        PCRE2_SIZE *start, PCRE2_SIZE *end);

void pcre2_local_code_free(pcre2_code *code);
void pcre2_local_match_data_free(pcre2_match_data *md);
void pcre2_local_match_context_free(pcre2_match_context *mctx);