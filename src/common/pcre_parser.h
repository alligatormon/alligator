#pragma once
#include "pcre2_local.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define REGEX_COUNTER 0
#define REGEX_INCREASE 1
#define REGEX_GAUGE 2

typedef struct regex_labels_node
{
	struct regex_labels_node *next;
	char *name;
	char *key;
} regex_labels_node;

typedef struct regex_labels
{
	regex_labels_node *head;
	regex_labels_node *tail;
	size_t size;
} regex_labels;

typedef struct regex_metric_node
{
	struct regex_metric_node *next;
	char *metric_name;
	regex_labels *labels;
	size_t labels_size;
	char *from;
	uint64_t value;
} regex_metric_node;

typedef struct regex_metric
{
	regex_metric_node *head;
	regex_metric_node *tail;
	size_t size;
	uint8_t type;
} regex_metric;

typedef struct regex_match
{	uint64_t nomatch;
	uint64_t null;
	uint64_t badoption;
	uint64_t badmagic;
	uint64_t unknown_node;
	uint64_t nomemory;
	uint64_t unknown_error;
	char *pattern;

	/* Read-only after compilation; safe to share between threads. Match
	 * data is deliberately not stored here: alligator entrypoints match the
	 * same shared patterns from several libuv threads and pcre2_match_data
	 * belongs to one thread, so callers create it per match. */
	pcre2_code *regex_compiled;
	/* Shared read-only match context. Never assign a JIT stack to it: JIT
	 * matching runs on a per-call machine stack, the thread-safe equivalent
	 * of PCRE1's unassigned-stack behaviour. */
	pcre2_match_context *match_context;
	/* Optional preallocated JIT stack; always NULL in current callers. */
	pcre2_jit_stack *jstack;
	/* 1 when regex_compiled has JIT compilation active. */
	int jit;

	regex_metric *metrics;
	/* Filled once at compile time; avoids pcre2_pattern_info on every match. */
	int pcre_name_count;
	int pcre_name_entry_size;
	const unsigned char *pcre_name_table;
} regex_match;

regex_match *regex_match_init(char *regexstring, regex_metric *metrics);
void regex_match_free(regex_match *rematch);
void pcre_match(regex_match *rematch, const char *regex_match_string);
void pcre_match_multi(regex_match **rematch, size_t rematch_size, const char *regex_match_string);
