#pragma once

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>
#include "amtail/type.h"
#include "external/amtail/variables.h"
#include "external/amtail/vm.h"
#include "events/context_arg.h"
#include "metric/namespace.h"
#include "metric/labels.h"
#include "common/rtime.h"

typedef struct amtail_ut_prog {
    char name[160];
    char path[600];
} amtail_ut_prog;

static unsigned amtail_ut_seq = 0;

static int amtail_ut_write_script(amtail_ut_prog *prog, const char *tag, const char *source)
{
    const char *tmpdir = getenv("TMPDIR");
    if (!tmpdir || !*tmpdir)
        tmpdir = "/tmp";
    snprintf(prog->name, sizeof(prog->name), "ut_amtail_%s_%u", tag, ++amtail_ut_seq);
    snprintf(prog->path, sizeof(prog->path), "%s/alligator-%s.mtail", tmpdir, prog->name);
    FILE *f = fopen(prog->path, "w");
    if (!f)
        return 0;
    size_t len = strlen(source);
    size_t wr = fwrite(source, 1, len, f);
    int closed = fclose(f);
    return wr == len && closed == 0;
}

static int amtail_ut_prog_init(amtail_ut_prog *prog, const char *tag, const char *source)
{
    memset(prog, 0, sizeof(*prog));
    if (!amtail_ut_write_script(prog, tag, source))
        return 0;

    json_t *j = json_object();
    if (!j)
        return 0;
    json_object_set_new(j, "name", json_string(prog->name));
    json_object_set_new(j, "script", json_string(prog->path));
    int rc = amtail_push(j);
    json_decref(j);
    return rc && amtail_node_get(prog->name) != NULL;
}

static int amtail_ut_push_path(const char *name, const char *path)
{
    json_t *j = json_object();
    if (!j)
        return 0;
    json_object_set_new(j, "name", json_string(name));
    json_object_set_new(j, "script", json_string(path));
    int rc = amtail_push(j);
    json_decref(j);
    return rc && amtail_node_get((char *)name) != NULL;
}

static void amtail_ut_prog_done(amtail_ut_prog *prog)
{
    if (!prog)
        return;
    if (prog->name[0] && amtail_node_get(prog->name))
        amtail_del(prog->name);
    if (prog->path[0])
        unlink(prog->path);
    memset(prog, 0, sizeof(*prog));
}

static context_arg *amtail_ut_carg(const char *prog_name, const char *script_path,
    const char *ns_name, const char *ctx_key)
{
    context_arg *carg = calloc(1, sizeof(*carg));
    if (!carg)
        return NULL;
    if (prog_name)
        carg->name = strdup(prog_name);
    if (script_path)
        carg->script = strdup(script_path);
    if (ctx_key)
        carg->key = strdup(ctx_key);
    if (ns_name) {
        carg->namespace = strdup(ns_name);
        carg->namespace_allocated = 1;
        insert_namespace(carg->namespace, 0, UINT64_MAX);
    }
    carg->ttl = -1;
    carg->curr_ttl = -1;
    carg->amtail_full_export_ttl_interval_sec = 3600;
    return carg;
}

static void amtail_ut_feed(context_arg *carg, const char *text)
{
    amtail_handler((char *)text, strlen(text), carg);
}

static int amtail_ut_set_fake_clock(const char *program_name, int64_t now_ns)
{
    amtail_node *an = amtail_node_get((char *)program_name);
    if (!an)
        return 0;
    if (!an->vm_thread)
        an->vm_thread = amtail_thread_init();
    if (!an->vm_thread)
        return 0;
    amtail_thread_set_fake_clock(an->vm_thread, now_ns);
    return 1;
}

static int amtail_ut_advance_fake_clock(const char *program_name, int64_t delta_ns)
{
    amtail_node *an = amtail_node_get((char *)program_name);
    if (!an || !an->vm_thread)
        return 0;
    amtail_thread_advance_clock(an->vm_thread, delta_ns);
    return 1;
}

static amtail_variable *amtail_ut_var(context_arg *carg, const char *key)
{
    if (!carg || !carg->amtail_variables || !key)
        return NULL;
    size_t len = strlen(key);
    amtail_lookup_key lk = { key, len };
    return alligator_ht_search_nolock(carg->amtail_variables, amtail_variable_compare,
        &lk, amtail_hash((char *)key, len));
}

static int amtail_ut_text_equals(context_arg *carg, const char *key, const char *expect)
{
    amtail_variable *var = amtail_ut_var(carg, key);
    return var && var->type == ALLIGATOR_VARTYPE_TEXT &&
           var->s && var->s->s && strcmp(var->s->s, expect) == 0;
}

static metric_node *amtail_ut_metric_v(const char *ns_name, const char *name, va_list ap)
{
    namespace_struct *ns = get_namespace((char *)ns_name);
    if (!ns || !ns->metrictree)
        return NULL;
    alligator_ht *hash = alligator_ht_init(NULL);
    if (!hash)
        return NULL;
    const char *k;
    while ((k = va_arg(ap, const char *)) != NULL) {
        const char *v = va_arg(ap, const char *);
        labels_hash_insert_nocache(hash, (char *)k, (char *)v);
    }
    labels_t *labels = labels_initiate(ns, hash, (char *)name, NULL, ns, 0);
    if (!labels) {
        labels_hash_free(hash);
        return NULL;
    }
    metric_node *m = metric_find(ns->metrictree, labels);
    labels_head_free(labels);
    return m;
}

static metric_node *amtail_ut_metric(const char *ns_name, const char *name, ...)
{
    va_list ap;
    va_start(ap, name);
    metric_node *m = amtail_ut_metric_v(ns_name, name, ap);
    va_end(ap);
    return m;
}

static int amtail_ut_metric_exists(const char *ns_name, const char *name, ...)
{
    va_list ap;
    va_start(ap, name);
    metric_node *m = amtail_ut_metric_v(ns_name, name, ap);
    va_end(ap);
    return m != NULL;
}

static int amtail_ut_metric_u64(const char *ns_name, const char *name, uint64_t *out, ...)
{
    va_list ap;
    va_start(ap, out);
    metric_node *m = amtail_ut_metric_v(ns_name, name, ap);
    va_end(ap);
    if (!m || !out)
        return 0;
    *out = m->u;
    return 1;
}

static int amtail_ut_metric_i64(const char *ns_name, const char *name, int64_t *out, ...)
{
    va_list ap;
    va_start(ap, out);
    metric_node *m = amtail_ut_metric_v(ns_name, name, ap);
    va_end(ap);
    if (!m || !out)
        return 0;
    *out = m->i;
    return 1;
}

static int amtail_ut_metric_double(const char *ns_name, const char *name, double *out, ...)
{
    va_list ap;
    va_start(ap, out);
    metric_node *m = amtail_ut_metric_v(ns_name, name, ap);
    va_end(ap);
    if (!m || !out)
        return 0;
    *out = m->d;
    return 1;
}

static int amtail_ut_lifecycle(const char *ns_name, const char *metric, const char *program,
    const char *context, const char *variable, uint64_t *out)
{
    return amtail_ut_metric_u64(ns_name, metric, out,
        "program", program, "context", context, "variable", variable, NULL);
}

static int amtail_ut_lifecycle_exists(const char *ns_name, const char *metric, const char *program,
    const char *context, const char *variable)
{
    return amtail_ut_metric_exists(ns_name, metric,
        "program", program, "context", context, "variable", variable, NULL);
}

static void test_amtail_lifecycle_delete_ttl_eviction_and_cleanup(void)
{
    static const char *source =
        "hidden text q_by_id by id limit 2\n"
        "counter total by id\n"
        "counter ttl_counter by id\n"
        "/^put (?P<id>\\w+) (?P<v>\\w+)$/ {\n"
        "  q_by_id[$id] = $v\n"
        "}\n"
        "/^qdel (?P<id>\\w+)$/ {\n"
        "  del q_by_id[$id]\n"
        "}\n"
        "/^inc (?P<id>\\w+)$/ {\n"
        "  total[$id]++\n"
        "}\n"
        "/^cdel (?P<id>\\w+)$/ {\n"
        "  del total[$id]\n"
        "}\n"
        "/^ttl (?P<id>\\w+)$/ {\n"
        "  ttl_counter[$id]++\n"
        "  del ttl_counter[$id] after 10s\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&prog, "lifecycle", source));
    const char *ns = "ut_amtail_lifecycle_ns";
    context_arg *carg = amtail_ut_carg(prog.name, prog.path, ns, "ctx-life");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    const int64_t sec = 1000000000LL;
    const int64_t base_ns = 5000000000000LL;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_set_fake_clock(prog.name, base_ns));

    amtail_ut_feed(carg, "put a 1\nput b 2\n");
    uint64_t u = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-life", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 2, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_evicted_total", prog.name, "ctx-life", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0, u);
    /* Hidden map must never export a per-key/per-queue_id series or label. */
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "q_by_id", "id", "a", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[a]"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[b]"));

    amtail_ut_feed(carg, "put c 3\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-life", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 2, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_evicted_total", prog.name, "ctx-life", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[a]"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[b]"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[c]"));

    amtail_ut_feed(carg, "qdel b\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_deleted_total", prog.name, "ctx-life", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-life", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[b]"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[c]"));

    /* Visible series deletion removes only the target key and its series. */
    amtail_ut_feed(carg, "inc k1\ninc k2\n");
    int64_t iv = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "total", &iv, "id", "k1", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_exists(ns, "total", "id", "k2", NULL));
    amtail_ut_feed(carg, "cdel k1\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "total", "id", "k1", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "total", "id", "k2", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_deleted_total", prog.name, "ctx-life", "total", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);

    /* TTL: value exists before deadline, absent at exact deadline via periodic GC. */
    amtail_ut_feed(carg, "ttl t1\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ttl_counter", "id", "t1", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_expired_total", prog.name, "ctx-life", "ttl_counter", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_advance_fake_clock(prog.name, 9 * sec));
    amtail_gc_all();
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ttl_counter", "id", "t1", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-life", "ttl_counter", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_advance_fake_clock(prog.name, sec));
    amtail_gc_all();
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ttl_counter", "id", "t1", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_expired_total", prog.name, "ctx-life", "ttl_counter", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-life", "ttl_counter", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0, u);

    /* Ingest-triggered GC reclaims entries not looked up again. */
    amtail_ut_feed(carg, "ttl t2\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ttl_counter", "id", "t2", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_advance_fake_clock(prog.name, 10 * sec));
    amtail_ut_feed(carg, "inc k4\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ttl_counter", "id", "t2", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_expired_total", prog.name, "ctx-life", "ttl_counter", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 2, u);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "total", "id", "k4", NULL));

    /* Teardown removes exported series and lifecycle metrics; periodic GC is safe after. */
    carg_free(carg);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "total", "id", "k2", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_entries", prog.name, "ctx-life", "q_by_id"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_deleted_total", prog.name, "ctx-life", "total"));
    amtail_gc_all();
    amtail_ut_prog_done(&prog);
}

static void test_amtail_limit_reclaim_expired_before_evict(void)
{
    static const char *source =
        "hidden text q_by_id by id limit 2\n"
        "text got\n"
        "/^put (?P<id>\\w+) (?P<v>\\w+)$/ {\n"
        "  q_by_id[$id] = $v\n"
        "}\n"
        "/^get (?P<id>\\w+)$/ {\n"
        "  got = q_by_id[$id]\n"
        "}\n"
        "/^exp (?P<id>\\w+)$/ {\n"
        "  del q_by_id[$id] after 10s\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_prog_init(&prog, "explimit", source));
    const char *ns = "ut_amtail_explimit_ns";
    context_arg *carg = amtail_ut_carg(prog.name, prog.path, ns, "ctx-explimit");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    const int64_t sec = 1000000000LL;
    const int64_t base_ns = 6000000000000LL;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_set_fake_clock(prog.name, base_ns));

    amtail_ut_feed(carg, "put a 1\nput b 2\nget a\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[a]"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[b]"));

    amtail_ut_feed(carg, "exp a\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_advance_fake_clock(prog.name, 10 * sec));
    /* One chunk: insert at capacity must reclaim expired a, not evict live b (GC runs only after the chunk). */
    amtail_ut_feed(carg, "put c 3\n");
    uint64_t u = 0;
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[a]"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[b]"));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "q_by_id[c]"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-explimit", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 2, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_expired_total", prog.name, "ctx-explimit", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_evicted_total", prog.name, "ctx-explimit", "q_by_id", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0, u);

    carg_free(carg);
    amtail_gc_all();
    amtail_ut_prog_done(&prog);
}

static void test_amtail_touch_delete_recreate_and_full_export(void)
{
    static const char *source =
        "counter c by id\n"
        "counter lim by id limit 2\n"
        "text tmp by id\n"
        "/^add (?P<id>\\w+) (?P<v>\\d+)$/ {\n"
        "  c[$id] = $v\n"
        "  tmp[$id] = $v\n"
        "}\n"
        "/^del (?P<id>\\w+)$/ {\n"
        "  del c[$id]\n"
        "  del tmp[$id]\n"
        "}\n"
        "/^lim (?P<id>\\w+)$/ {\n"
        "  lim[$id]++\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&prog, "touch", source));
    const char *ns = "ut_amtail_touch_ns";
    context_arg *carg = amtail_ut_carg(prog.name, prog.path, ns, "ctx-touch");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    /* First chunk forces a full export: create+delete in the same pass. */
    amtail_ut_feed(carg, "add a 1\ndel a\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "c", "id", "a", NULL));
    uint64_t entries = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-touch", "c", &entries));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0, entries);

    /* Touched export after create+delete in one chunk must not dereference or emit removed key. */
    carg->amtail_last_ttl_refresh_sec = (int64_t)setrtime().sec;
    amtail_ut_feed(carg, "add b 2\ndel b\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "c", "id", "b", NULL));

    /* Delete and recreate the same key in one chunk: fresh value, no stale touch dedup. */
    amtail_ut_feed(carg, "add x 5\ndel x\nadd x 7\n");
    int64_t iv = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "c", &iv, "id", "x", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_deleted_total", prog.name, "ctx-touch", "c", &entries));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 3, entries);

    /* Eviction of a visible limited map removes its already exported series immediately. */
    amtail_ut_feed(carg, "lim a\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "a", NULL));
    amtail_ut_feed(carg, "lim b\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "b", NULL));
    amtail_ut_feed(carg, "lim c\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "a", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "b", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "c", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_evicted_total", prog.name, "ctx-touch", "lim", &entries));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, entries);

    /* Force a full export: deleted/evicted keys must not resurrect. */
    carg->amtail_last_ttl_refresh_sec = 0;
    amtail_ut_feed(carg, "add q 1\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "c", "id", "q", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "c", "id", "x", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "c", "id", "a", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "c", "id", "b", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "a", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "b", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "lim", "id", "c", NULL));

    carg_free(carg);
    amtail_gc_all();
    amtail_ut_prog_done(&prog);
}

static void test_amtail_visible_cleanup_histogram_labels_transform(void)
{
    static const char *source =
        "counter ut_hist_req by code\n"
        "gauge ut_hist_load by code\n"
        "histogram ut_hist_lat by code buckets 1, 5\n"
        "/^hit (?P<code>\\w+) (?P<v>\\d+)$/ {\n"
        "  ut_hist_req[$code]++\n"
        "  ut_hist_load[$code] = $v\n"
        "  ut_hist_lat[$code] = $v\n"
        "}\n"
        "/^drop (?P<code>\\w+)$/ {\n"
        "  del ut_hist_req[$code]\n"
        "  del ut_hist_load[$code]\n"
        "  del ut_hist_lat[$code]\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&prog, "visible", source));
    const char *ns = "ut_amtail_visible_ns";
    context_arg *carg = amtail_ut_carg(prog.name, prog.path, ns, "ctx-vis");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    carg->labels = alligator_ht_init(NULL);
    labels_hash_insert_nocache(carg->labels, "env", "ut");
    json_error_t error;
    carg->metricstransform = json_loads(
        "{\"transforms\":[{\"include\":\"^ut_hist_.*$\",\"match_type\":\"regexp\","
        "\"operations\":[{\"action\":\"update_label\",\"label\":\"code\","
        "\"value_actions\":[{\"regex\":\"^200$\",\"replacement\":\"ok\"}]}]}]}",
        0, &error);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->metricstransform);

    amtail_ut_feed(carg, "hit 200 2\nhit 500 7\n");
    int64_t iv = 0;
    double dv = 0;
    uint64_t uv = 0;
    /* Context labels + transform are applied consistently for export and delete. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "ut_hist_req", &iv, "code", "ok", "env", "ut", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "ut_hist_req", &iv, "code", "500", "env", "ut", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "ut_hist_load", &dv, "code", "ok", "env", "ut", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 2.0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "ut_hist_load", &dv, "code", "500", "env", "ut", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 7.0);

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_u64(ns, "ut_hist_lat_bucket", &uv, "code", "ok", "env", "ut", "le", "1", NULL));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 0, uv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_u64(ns, "ut_hist_lat_bucket", &uv, "code", "ok", "env", "ut", "le", "5", NULL));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, uv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_u64(ns, "ut_hist_lat_bucket", &uv, "code", "ok", "env", "ut", "le", "+Inf", NULL));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, uv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "ut_hist_lat_sum", &dv, "code", "ok", "env", "ut", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 2.0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_u64(ns, "ut_hist_lat_count", &uv, "code", "ok", "env", "ut", NULL));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, uv);

    /* Delete 200: every metric family and bucket component disappears; sibling 500 survives. */
    amtail_ut_feed(carg, "drop 200\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_req", "code", "ok", "env", "ut", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_load", "code", "ok", "env", "ut", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_bucket", "code", "ok", "env", "ut", "le", "1", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_bucket", "code", "ok", "env", "ut", "le", "5", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_bucket", "code", "ok", "env", "ut", "le", "+Inf", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_sum", "code", "ok", "env", "ut", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_count", "code", "ok", "env", "ut", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_req", "code", "500", "env", "ut", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_load", "code", "500", "env", "ut", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
        amtail_ut_metric(ns, "ut_hist_lat_bucket", "code", "500", "env", "ut", "le", "1", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_bucket", "code", "500", "env", "ut", "le", "5", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_bucket", "code", "500", "env", "ut", "le", "+Inf", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_sum", "code", "500", "env", "ut", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_count", "code", "500", "env", "ut", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "ut_hist_lat_sum", &dv, "code", "500", "env", "ut", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 7.0);

    /* Lifecycle metrics use the same context-label pipeline as other series. */
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__,
        amtail_ut_metric(ns, "alligator_mtail_variables_entries",
            "program", prog.name, "context", "ctx-vis", "variable", "ut_hist_lat",
            "env", "ut", NULL));

    /* Full export after deletion must not resurrect dropped 200 series. */
    carg->amtail_last_ttl_refresh_sec = 0;
    amtail_ut_feed(carg, "hit 404 3\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_req", "code", "ok", "env", "ut", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_sum", "code", "ok", "env", "ut", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_req", "code", "404", "env", "ut", NULL));

    carg_free(carg);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_req", "code", "500", "env", "ut", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "ut_hist_lat_sum", "code", "500", "env", "ut", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        amtail_ut_metric(ns, "alligator_mtail_variables_entries",
            "program", prog.name, "context", "ctx-vis", "variable", "ut_hist_lat",
            "env", "ut", NULL));
    amtail_ut_prog_done(&prog);
}

static void test_amtail_carg_copy_and_teardown(void)
{
    static const char *source =
        "counter cc by id\n"
        "/^hit (?P<id>\\w+)$/ {\n"
        "  cc[$id]++\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&prog, "copy", source));
    const char *ns = "ut_amtail_copy_ns";
    context_arg *carg = amtail_ut_carg(prog.name, prog.path, ns, "ctx-copy");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    amtail_ut_feed(carg, "hit a\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "cc", "id", "a", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->amtail_variables);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg->amtail_binding);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->amtail_variables_prepared);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->amtail_last_ttl_refresh_sec != 0);

    context_arg *copy = carg_copy(carg);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, copy);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, copy->amtail_variables);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, copy->amtail_tail);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, copy->amtail_touch_buf);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, copy->amtail_touch_n);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, copy->amtail_touch_cap);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, copy->amtail_touch_seq);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, copy->amtail_last_ttl_refresh_sec);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, copy->amtail_variables_prepared);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, copy->amtail_binding);

    carg_free(copy);
    /* Freeing a copy with no binding must not tear down the source generation. */
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "cc", "id", "a", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_entries", prog.name, "ctx-copy", "cc"));

    carg_free(carg);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "cc", "id", "a", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_entries", prog.name, "ctx-copy", "cc"));
    amtail_gc_all();
    amtail_ut_prog_done(&prog);
}

static void test_amtail_separate_contexts_independent(void)
{
    static const char *source =
        "counter sc by id\n"
        "/^hit (?P<id>\\w+)$/ {\n"
        "  sc[$id]++\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&prog, "contexts", source));
    const char *ns1 = "ut_amtail_contexts_ns1";
    const char *ns2 = "ut_amtail_contexts_ns2";
    context_arg *c1 = amtail_ut_carg(prog.name, prog.path, ns1, "ctx-1");
    context_arg *c2 = amtail_ut_carg(prog.name, prog.path, ns2, "ctx-2");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, c1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, c2);

    amtail_ut_feed(c1, "hit a\n");
    amtail_ut_feed(c2, "hit b\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns1, "sc", "id", "a", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns1, "sc", "id", "b", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns2, "sc", "id", "b", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns2, "sc", "id", "a", NULL));
    uint64_t u = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns1, "alligator_mtail_variables_entries", prog.name, "ctx-1", "sc", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns2, "alligator_mtail_variables_entries", prog.name, "ctx-2", "sc", &u));
    assert_equal_uint(__FILE__, __FUNCTION__, __LINE__, 1, u);

    carg_free(c1);
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns2, "sc", "id", "b", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns1, "sc", "id", "a", NULL));
    carg_free(c2);
    amtail_gc_all();
    amtail_ut_prog_done(&prog);
}

typedef struct amtail_gc_handler_arg {
    context_arg *carg;
    int iterations;
    int failures;
    int *done;
} amtail_gc_handler_arg;

static void *amtail_gc_handler_thread(void *argp)
{
    amtail_gc_handler_arg *arg = argp;
    for (int i = 0; i < arg->iterations; ++i) {
        char line[64];
        snprintf(line, sizeof(line), "hit k%d\n", i % 64);
        amtail_handler(line, strlen(line), arg->carg);
        if (!arg->carg->parser_status)
            ++arg->failures;
    }
    __atomic_store_n(arg->done, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void *amtail_gc_thread(void *argp)
{
    amtail_gc_handler_arg *arg = argp;
    while (!__atomic_load_n(arg->done, __ATOMIC_ACQUIRE))
        amtail_gc_all();
    return NULL;
}

static void test_amtail_gc_handler_concurrency(void)
{
    static const char *source =
        "counter gc_counter by id\n"
        "hidden text gc_map by id limit 16\n"
        "/^hit (?P<id>\\w+)$/ {\n"
        "  gc_counter[$id]++\n"
        "  gc_map[$id] = $id\n"
        "  del gc_map[$id] after 1h\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&prog, "gcrace", source));
    const char *ns = "ut_amtail_gcrace_ns";
    context_arg *carg = amtail_ut_carg(prog.name, prog.path, ns, "ctx-gcrace");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);

    int done = 0;
    amtail_gc_handler_arg harg = { .carg = carg, .iterations = 600, .failures = 0, .done = &done };
    amtail_gc_handler_arg gparg = { .done = &done };
    pthread_t ht;
    pthread_t gt;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_create(&ht, NULL, amtail_gc_handler_thread, &harg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_create(&gt, NULL, amtail_gc_thread, &gparg));
    pthread_join(ht, NULL);
    pthread_join(gt, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, harg.failures);
    int64_t iv = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "gc_counter", &iv, "id", "k0", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, iv > 0);
    uint64_t entries = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle(ns, "alligator_mtail_variables_entries", prog.name, "ctx-gcrace", "gc_map", &entries));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, entries == 16);

    carg_free(carg);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "gc_counter", "id", "k0", NULL));
    amtail_gc_all();
    amtail_ut_prog_done(&prog);
}

typedef struct amtail_reload_handler_arg {
    context_arg *carg;
    int iterations;
    int failures;
} amtail_reload_handler_arg;

static void *amtail_reload_handler_thread(void *argp)
{
    amtail_reload_handler_arg *arg = argp;
    for (int i = 0; i < arg->iterations; ++i) {
        char line[64];
        snprintf(line, sizeof(line), "set k%d\n", i % 8);
        amtail_handler(line, strlen(line), arg->carg);
        if (!arg->carg->parser_status)
            ++arg->failures;
    }
    return NULL;
}

typedef struct amtail_reload_push_arg {
    amtail_ut_prog *p1;
    amtail_ut_prog *p2;
    int iterations;
    int failures;
} amtail_reload_push_arg;

static void *amtail_reload_push_thread(void *argp)
{
    amtail_reload_push_arg *arg = argp;
    for (int i = 0; i < arg->iterations; ++i) {
        amtail_ut_prog *p = (i & 1) ? arg->p2 : arg->p1;
        if (!amtail_ut_push_path(p->name, p->path))
            ++arg->failures;
    }
    return NULL;
}

static void test_amtail_reload_generation_reset_and_concurrency(void)
{
    static const char *source1 =
        "counter oldm by id\n"
        "/^set (?P<id>\\w+)$/ {\n"
        "  oldm[$id]++\n"
        "}\n";
    static const char *source2 =
        "counter newm by id\n"
        "/^set (?P<id>\\w+)$/ {\n"
        "  newm[$id]++\n"
        "}\n";

    amtail_ut_prog p1;
    amtail_ut_prog p2;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&p1, "reload1", source1));
    /* The second script uses the same program name so push replaces the live node. */
    amtail_ut_prog p2_tmp;
    memset(&p2_tmp, 0, sizeof(p2_tmp));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_write_script(&p2_tmp, "reload2", source2));
    snprintf(p2.name, sizeof(p2.name), "%s", p1.name);
    snprintf(p2.path, sizeof(p2.path), "%s", p2_tmp.path);
    memset(&p2_tmp.path, 0, sizeof(p2_tmp.path));

    const char *ns = "ut_amtail_reload_ns";
    context_arg *carg = amtail_ut_carg(p1.name, p1.path, ns, "ctx-reload");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    amtail_ut_feed(carg, "set a\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "oldm", "id", "a", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->amtail_variables_prepared);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_entries", p1.name, "ctx-reload", "oldm"));

    /* Replace script under the same program name. Next handler resets old generation,
     * deletes old series and lifecycle metrics, and reconstructs variable declarations. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_push_path(p2.name, p2.path));
    amtail_ut_feed(carg, "set b\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "oldm", "id", "a", NULL));
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "newm", "id", "b", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_entries", p1.name, "ctx-reload", "oldm"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_entries", p2.name, "ctx-reload", "newm"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->amtail_variables_prepared);

    /* Reload racing active ingestion/touched export must not free live stores/nodes. */
    amtail_reload_handler_arg harg = { .carg = carg, .iterations = 300, .failures = 0 };
    amtail_reload_push_arg parg = { .p1 = &p1, .p2 = &p2, .iterations = 80, .failures = 0 };
    pthread_t ht;
    pthread_t pt;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_create(&ht, NULL, amtail_reload_handler_thread, &harg));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, pthread_create(&pt, NULL, amtail_reload_push_thread, &parg));
    pthread_join(pt, NULL);
    pthread_join(ht, NULL);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, harg.failures);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, parg.failures);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, carg->amtail_variables_prepared);

    /* Final deterministic generation: p1 installed, then delete node while binding is live. */
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_push_path(p1.name, p1.path));
    amtail_ut_feed(carg, "set final\n");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "oldm", "id", "final", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "newm", "id", "final", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_lifecycle_exists(ns, "alligator_mtail_variables_entries", p1.name, "ctx-reload", "oldm"));

    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_del(p1.name));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_node_get(p1.name));
    /* Node deletion must not free the node while the binding still owns a reference;
     * carg_free releases the binding and resets the generation safely. */
    carg_free(carg);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_metric(ns, "oldm", "id", "final", NULL));
    amtail_gc_all();

    unlink(p1.path);
    unlink(p2.path);
    memset(&p1, 0, sizeof(p1));
    memset(&p2, 0, sizeof(p2));
}

static void test_amtail_missing_expired_and_capture_lookup(void)
{
    static const char *source =
        "hidden text cap_text\n"
        "counter cap_counter\n"
        "gauge cap_gauge\n"
        "counter keyed by tag\n"
        "counter keyed_missing by tag\n"
        "counter eq_missing\n"
        "hidden text cap_named_optional\n"
        "hidden text cap_numbered_optional\n"
        "hidden text cap_stale_named\n"
        "hidden text text_missing\n"
        "hidden text text_tolower_missing\n"
        "hidden text exp_src by k\n"
        "counter exp_counter by k\n"
        "gauge exp_gauge by k\n"
        "hidden text expired_read_text\n"
        "counter expired_read_counter\n"
        "gauge expired_read_gauge\n"
        "/^seed$/ {\n"
        "  cap_text = \"old\"\n"
        "  cap_counter = 42\n"
        "  cap_gauge = 3.5\n"
        "}\n"
        "/^missing$/ {\n"
        "  cap_text = $gone\n"
        "  text_missing = $gone\n"
        "  text_tolower_missing = tolower($gone)\n"
        "  cap_counter = $gone\n"
        "  cap_gauge = $gone\n"
        "  if ($gone == 0) {\n"
        "    eq_missing = 1\n"
        "  }\n"
        "  keyed_missing[$gone]++\n"
        "  keyed_missing[$9]++\n"
        "}\n"
        "/^cap (?P<a>\\w+)(?:-(?P<b>\\w+))?$/ {\n"
        "  cap_named_optional = $b\n"
        "  cap_numbered_optional = $2\n"
        "  keyed[$2]++\n"
        "}\n"
        "/^stale (?P<b>\\w+)$/ {\n"
        "  /^stale (?P<b>bar)?foo$/ {\n"
        "    cap_stale_named = $b\n"
        "  }\n"
        "}\n"
        "/^exp-set$/ {\n"
        "  exp_src[x] = \"alive\"\n"
        "  exp_counter[x] = 7\n"
        "  exp_gauge[x] = 9.5\n"
        "  del exp_src[x] after 1s\n"
        "  del exp_counter[x] after 1s\n"
        "  del exp_gauge[x] after 1s\n"
        "  cap_text = \"stale2\"\n"
        "}\n"
        "/^exp-read$/ {\n"
        "  expired_read_text = exp_src[x]\n"
        "  cap_text = exp_src[x]\n"
        "  expired_read_counter = exp_counter[x]\n"
        "  expired_read_gauge = exp_gauge[x]\n"
        "}\n";

    amtail_ut_prog prog;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_prog_init(&prog, "lookup", source));
    const char *ns = "ut_amtail_lookup_ns";
    context_arg *carg = amtail_ut_carg(prog.name, prog.path, ns, "ctx-lookup");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, carg);
    const int64_t sec = 1000000000LL;
    const int64_t base_ns = 6000000000000LL;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_set_fake_clock(prog.name, base_ns));

    /* Missing references resolve to empty/zero and overwrite stale destinations. */
    amtail_ut_feed(carg, "seed\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_text", "old"));
    int64_t iv = 0;
    double dv = 0;
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "cap_counter", &iv, NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 42, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "cap_gauge", &dv, NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 3.5);

    amtail_ut_feed(carg, "missing\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_text", ""));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "text_missing", ""));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "text_tolower_missing", ""));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "cap_counter", &iv, NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "cap_gauge", &dv, NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 0.0);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "eq_missing", &iv, NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, iv);
    amtail_variable *kvar = amtail_ut_var(carg, "keyed_missing[]");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, kvar);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, kvar->type == ALLIGATOR_VARTYPE_COUNTER);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 2, kvar->i);
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        amtail_ut_metric(ns, "keyed_missing", "tag", "$gone", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__,
        amtail_ut_metric(ns, "keyed_missing", "tag", "$9", NULL));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "keyed_missing[$gone]"));

    /* Optional unmatched named/numbered captures resolve to empty, including keys. */
    amtail_ut_feed(carg, "cap foo\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_named_optional", ""));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_numbered_optional", ""));
    kvar = amtail_ut_var(carg, "keyed[]");
    assert_ptr_notnull(__FILE__, __FUNCTION__, __LINE__, kvar);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, kvar->type == ALLIGATOR_VARTYPE_COUNTER);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, kvar->i);

    amtail_ut_feed(carg, "cap foo-bar\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_named_optional", "bar"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_numbered_optional", "bar"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "keyed", &iv, "tag", "bar", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, iv);

    /* Inner trailing unmatched named group clears a stale outer capture. */
    amtail_ut_feed(carg, "stale foo\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_stale_named", ""));

    /* Expired references resolve to empty/zero and overwrite stale destinations. */
    amtail_ut_feed(carg, "exp-set\n");
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "exp_src[x]", "alive"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_text", "stale2"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "exp_counter", &iv, "k", "x", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 7, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "exp_gauge", &dv, "k", "x", NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 9.5);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_advance_fake_clock(prog.name, sec));
    amtail_ut_feed(carg, "exp-read\n");
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "exp_src[x]"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "exp_counter[x]"));
    assert_ptr_null(__FILE__, __FUNCTION__, __LINE__, amtail_ut_var(carg, "exp_gauge[x]"));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "expired_read_text", ""));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, amtail_ut_text_equals(carg, "cap_text", ""));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_i64(ns, "expired_read_counter", &iv, NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 0, iv);
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1,
        amtail_ut_metric_double(ns, "expired_read_gauge", &dv, NULL));
    assert_equal_int(__FILE__, __FUNCTION__, __LINE__, 1, dv == 0.0);

    carg_free(carg);
    amtail_gc_all();
    amtail_ut_prog_done(&prog);
}

static void test_amtail_suite(void)
{
    test_amtail_lifecycle_delete_ttl_eviction_and_cleanup();
    test_amtail_limit_reclaim_expired_before_evict();
    test_amtail_touch_delete_recreate_and_full_export();
    test_amtail_visible_cleanup_histogram_labels_transform();
    test_amtail_carg_copy_and_teardown();
    test_amtail_separate_contexts_independent();
    test_amtail_gc_handler_concurrency();
    test_amtail_reload_generation_reset_and_concurrency();
    test_amtail_missing_expired_and_capture_lookup();
}
