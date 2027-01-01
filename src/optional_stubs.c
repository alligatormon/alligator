#include <stdint.h>
#include <stddef.h>
#include <string.h>

#include "events/context_arg.h"

#ifdef ALLIGATOR_NO_POSTGRESQL
#include "parsers/postgresql.h"

char *postgresql_client(context_arg *carg)
{
	(void)carg;
	return NULL;
}

int postgresql_run(void *arg)
{
	(void)arg;
	return 0;
}

int postgresql_poll_abandon(context_arg *carg)
{
	(void)carg;
	return 0;
}

context_arg *postgresql_create_dbcarg_from_carg(context_arg *carg, char *cargname, char *url, char *ns)
{
	(void)carg;
	(void)cargname;
	(void)url;
	(void)ns;
	return NULL;
}

const char *postgresql_error_reason(const char *errmsg)
{
	(void)errmsg;
	return "postgresql support is disabled";
}

void postgresql_connect_ok(context_arg *carg, uint64_t ok)
{
	(void)carg;
	(void)ok;
}

void postgresql_client_del(context_arg *carg)
{
	(void)carg;
}

void postgresql_client_handler(void)
{
}

void pg_parser_push(void)
{
}

void pgbouncer_parser_push(void)
{
}

void odyssey_parser_push(void)
{
}

void pgpool_parser_push(void)
{
}
#endif

#ifdef ALLIGATOR_NO_KAFKA
#include "parsers/kafka.h"
#include "events/kafka_consumer.h"
#include "common/log_kafka.h"

void kafka_parser_push(void)
{
}

int kafka_aggregator(context_arg *carg)
{
	(void)carg;
	return 0;
}

void kafka_client_del(context_arg *carg)
{
	(void)carg;
}

int kafka_query_param(const char *query, const char *name, char *out, size_t outlen)
{
	(void)query;
	(void)name;
	if (out && outlen)
		out[0] = '\0';
	return 0;
}

int kafka_name_allowed(const char *name, const char *include_re, const char *exclude_re)
{
	(void)name;
	(void)include_re;
	(void)exclude_re;
	return 0;
}

char *kafka_consumer_handler(context_arg *carg)
{
	(void)carg;
	return NULL;
}

void kafka_consumer_handler_del(context_arg *carg)
{
	(void)carg;
}

int kafka_consumer_split_query(const char *query_url, char **topic, char **opts)
{
	(void)query_url;
	if (topic)
		*topic = NULL;
	if (opts)
		*opts = NULL;
	return -1;
}

int log_channel_is_kafka(const log_channel *ch)
{
	return ch && ch->dest_kind == LOG_DEST_KAFKA;
}

void log_kafka_sink_open(log_channel *ch, const char *dest)
{
	(void)ch;
	(void)dest;
}

void log_kafka_sink_close(log_channel *ch)
{
	if (ch)
		ch->kafka_sink = NULL;
}

int log_kafka_sink_write(log_channel *ch, const char *data, size_t len, const char *kind)
{
	(void)ch;
	(void)data;
	(void)len;
	(void)kind;
	return -1;
}

uint64_t log_kafka_sink_dropped(const log_channel *ch)
{
	(void)ch;
	return 0;
}
#endif

#ifdef ALLIGATOR_NO_LIBVIRT
#include "cadvisor/libvirt.h"

int libvirt(void)
{
	return 0;
}
#endif

#ifdef ALLIGATOR_NO_SYSTEMD
#include "system/linux/systemd.h"

int systemd_check_service(char *service, char *username, systemd_service_status *st)
{
	(void)service;
	(void)username;
	if (st)
		memset(st, 0, sizeof(*st));
	return 0;
}
#endif
