#pragma once
#include "events/context_arg.h"
#include "dstructures/ht.h"
uint8_t cluster_pass(context_arg *carg, char *name, alligator_ht *lbl, void* value, int8_t type, uint64_t dt_type, int64_t sample_ts_ms, uint8_t sample_ts_set);
