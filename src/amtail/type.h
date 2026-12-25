#pragma once

#include "dstructures/ht.h"
#include "jansson.h"
#include "events/context_arg.h"
#include "external/amtail/generator.h"
#include <uv.h>
#include <pthread.h>

typedef struct amtail_thread amtail_thread;

typedef struct amtail_node {
    char *name;
    char *key;
    char *script;
    amtail_bytecode *bytecode;
    string *tail;
    alligator_ht *variables;
    alligator_ht *labels;
	amtail_log_level amtail_ll;
    uv_mutex_t lock;
    /* One VM thread per compiled script — reused across UDP lines (avoids huge calloc/memset per line). */
    amtail_thread *vm_thread;
    /* Reference count protected by the global amtail registry mutex. The registry
     * hash owns one reference; active context bindings own additional references
     * so script replacement/deletion can defer freeing until users finish. */
    uint32_t refs;
    uint8_t removed;
    tommy_node node;
} amtail_node;

int amtail_node_compare(const void* arg, const void* obj);
amtail_node *amtail_node_get(char *name);
amtail_node *amtail_node_get_any(void);
amtail_node *amtail_node_acquire(char *name);
amtail_node *amtail_node_acquire_any(void);
void amtail_node_release(amtail_node *an);
int amtail_node_install(amtail_node *an);
int amtail_node_remove(char *name);
void amtail_node_free(amtail_node *an);
int amtail_init();
void amtail_free();
void amtail_parser_push();
int amtail_del(char *name);
int amtail_push(json_t *amtail);
void amtail_handler(char *metrics, size_t size, context_arg *carg);
/* Periodic housekeeping: run expiry GC for all bound mtail contexts under their locks. */
void amtail_gc_all(void);
/* Tear down one context's mtail runtime state (called from carg_free before its fields are freed). */
void amtail_carg_cleanup(context_arg *carg);
