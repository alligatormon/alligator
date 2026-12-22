#include "main.h"
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include "resolver/resolver.h"
#include "alligator_version.h"
#include "events/a_signal.h"
#include "x509/type.h"
#include "query/type.h"
#include "events/system_scrape.h"
#include "events/icmp.h"
#include "events/udp.h"
#include "events/tls.h"
#include "common/revocation.h"
#include "common/aggregator.h"
#include "metric/metric_dump.h"
#include "events/filetailer.h"
#include "config/parser.h"
#include "config/env.h"
#include "events/client.h"
#include "parsers/postgresql.h"
#include "events/filetailer.h"
#include "puppeteer/puppeteer.h"
#include "chromecdp/chromecdp.h"
#include "cluster/type.h"
#include "common/logs.h"
#include "common/url.h"
#include "common/stop.h"
#include "dstructures/ht.h"
#include "system/common.h"
#include "common/xxh.h"
#include "parsers/multiparser.h"
#include "amtail/type.h"
#include "vrl/type.h"
#include "cluster/k8s_peers.h"

aconf *ac;


void system_metric_initialize()
{
	extern aconf *ac;
	ac->metric_cache_hits = 0;
	ac->metric_allocates = 0;
	ac->metric_freed = 0;
}

void tcp_server_initialize()
{
	extern aconf *ac;
	ac->tcp_server_handler = calloc(1, sizeof(alligator_ht));
	alligator_ht_init(ac->tcp_server_handler);
}

//void tls_initialize()
//{
//	SSL_library_init();
//	SSL_load_error_strings();
//}

aconf* configuration()
{
	ac = calloc(1, sizeof(*ac));
	ac->aggregator = calloc(1, sizeof(alligator_ht));
	ac->pg_aggregator = calloc(1, sizeof(alligator_ht));
	ac->cass_aggregator = calloc(1, sizeof(alligator_ht));
	ac->file_aggregator = calloc(1, sizeof(alligator_ht));
	ac->zk_aggregator = calloc(1, sizeof(alligator_ht));
	ac->my_aggregator = calloc(1, sizeof(alligator_ht));
	ac->uggregator = calloc(1, sizeof(alligator_ht));

	ac->uv_cache_fs = calloc(1, sizeof(tommy_list));
	tommy_list_init(ac->uv_cache_fs);

	ac->uv_cache_timer = calloc(1, sizeof(tommy_list));
	tommy_list_init(ac->uv_cache_timer);

	alligator_ht_init(ac->uggregator);
	ac->aggregator_startup = 1500;
	ac->aggregator_repeat = 10000;
	ac->file_aggregator_repeat = 10000;

	ac->scheduler_startup = 13000;

	ac->udpaggregator = calloc(1, sizeof(alligator_ht));
	alligator_ht_init(ac->udpaggregator);
	ac->scheduler = alligator_ht_init(NULL);
	ac->enrichment_tables = alligator_ht_init(NULL);

	ac->iggregator = calloc(1, sizeof(alligator_ht));
	ac->iggregator_startup = 1000;
	ac->iggregator_repeat = 10000;
	ac->ping_hash = calloc(1, sizeof(alligator_ht));
	ac->ping_id = 0;

	ac->unixgram_aggregator = calloc(1, sizeof(alligator_ht));
	alligator_ht_init(ac->unixgram_aggregator);
	ac->unixgram_aggregator_startup = 1000;
	ac->unixgram_aggregator_repeat = 1000;

	ac->system_aggregator = alligator_ht_init(NULL);
	ac->system_aggregator_startup = 1000;
	ac->system_aggregator_repeat = 10000;

	ac->process_spawner = calloc(1, sizeof(alligator_ht));
	ac->process_shell = strdup("/bin/sh");
	url_scheme_allow_init_default();

	ac->lang_aggregator = calloc(1, sizeof(alligator_ht));

	ac->fs_x509 = calloc(1, sizeof(alligator_ht));
	ac->tls_fs_startup = 4500;
	ac->tls_fs_repeat = 60000;

	//ac->puppeteer = calloc(1, sizeof(alligator_ht));
	ac->puppeteer  = alligator_ht_init(NULL);
	ac->chromecdp  = alligator_ht_init(NULL);
	ac->chromecdp_port = 0; /* 0 means use CHROMECDP_DEFAULT_PORT */
	ac->chromecdp_exec = NULL;
	ac->action = calloc(1, sizeof(alligator_ht));
	ac->probe = calloc(1, sizeof(alligator_ht));
	ac->cluster = calloc(1, sizeof(alligator_ht));
	ac->query = alligator_ht_init(NULL);
	ac->query_startup = 5000;
	ac->query_repeat = 10000;

	ac->grok = alligator_ht_init(NULL);
	ac->otlp_traces = alligator_ht_init(NULL);

	ac->cluster_startup = 1500;
	ac->cluster_reload = 10000;
	ac->cluster_repeat = 10000;

	ac->modules = alligator_ht_init(NULL);

	ac->file_stat = calloc(1, sizeof(alligator_ht));

	alligator_ht_init(ac->aggregator);
	alligator_ht_init(ac->pg_aggregator);
	alligator_ht_init(ac->cass_aggregator);
	alligator_ht_init(ac->file_aggregator);
	alligator_ht_init(ac->zk_aggregator);
	alligator_ht_init(ac->my_aggregator);
	alligator_ht_init(ac->iggregator);
	alligator_ht_init(ac->process_spawner);
	alligator_ht_init(ac->lang_aggregator);
	alligator_ht_init(ac->fs_x509);
	alligator_ht_init(ac->action);
	alligator_ht_init(ac->probe);
	alligator_ht_init(ac->cluster);
	alligator_ht_init(ac->file_stat);
	alligator_ht_init(ac->ping_hash);

	ac->entrypoints = alligator_ht_init(NULL);

	ac->aggregators = alligator_ht_init(NULL);

	ac->resolver = alligator_ht_init(NULL);

	ac->threads = alligator_ht_init(NULL);
	amtail_init();
	vrl_engine_init();

	ac->request_cnt = 0;
	ts_initialize();
	aggregate_ctx_init();
	system_initialize();
	system_metric_initialize();
	//tls_initialize();
	tcp_server_initialize();

	ac->log_level = L_ERROR;
	ac->log_time = 0;
	ac->log_time_format = NULL;
	log_channels_init();
	ac->ttl = 300;
	ac->percentile_buffer_min = 0;
	ac->percentile_calc_every = 0;
	ac->quantile_window = 0;
	ac->quantile_window_empty = QUANTILE_WINDOW_EMPTY_DELETE;
	ac->persistence_period = 10000;

	ac->metrictree_hashfunc = xxh3_run;
	ac->metrictree_hashfunc_get = xxh3_get;

	return ac;
}

void restore_settings()
{
	if (ac->persistence_dir)
		metric_restore();

	filestat_restore();
}

void print_help()
{
	printf("Alligator is aggregator for system and software metrics. Version: \"%s\".\nUsage: alligator [-h] [/path/to/config].\nDefault config path \"%s\"\nOptions:\n\t-h, --help\tHelp message\n\t-l <num>\tLog level\n\t-v, --version\tVersion message\n", ALLIGATOR_VERSION, DEFAULT_CONF_PATH);
}

void print_version()
{
	printf("Alligator is aggregator for system and software metrics. Version: \"%s\".\n", ALLIGATOR_VERSION);
}

int parse_args(int argc, char **argv)
{
	int ret = 0;
	if (argc < 2)
		return 0;

	uint64_t i;
	for (i = 1; i < argc; i++)
	{
		if (!strncmp(argv[i], "-h", 2))
		{
			print_help();
			exit(0);
		}
		else if (!strncmp(argv[i], "-v", 2))
		{
			print_version();
			exit(0);
		}
		else if (!strncmp(argv[i], "-l", 2))
		{
			++i;
			if (i >= (uint64_t)argc || !argv[i]) {
				fprintf(stderr, "Option -l requires a value (off|fatal|error|warn|info|debug|trace or 0-6)\n");
				break;
			}
			{
				int parsed;
				if (!log_level_parse(argv[i], strlen(argv[i]), &parsed)) {
					fprintf(stderr, "Option -l: unknown log level '%s' (off|fatal|error|warn|info|debug|trace or 0-6)\n", argv[i]);
					break;
				}
				ac->log_level = parsed;
			}
		}
		else if (!strncmp(argv[i], "--help", 6))
		{
			print_help();
			exit(0);
		}
		else if (!strncmp(argv[i], "--version", 9))
		{
			print_version();
			exit(0);
		}
		else
		{
			parse_configs(argv[i]);
			ret = 1;
		}
	}

	return ret;
}

void set_workers(uint64_t workers) {
	if (!workers)
		return;

	char cpus[20];
	snprintf(cpus, 19, "%"PRIu64, workers);
	setenv("UV_THREADPOOL_SIZE", cpus, 1);
}

int main(int argc, char **argv, char **envp)
{
	ac = configuration();
	log_default();

	uv_loop_t *loop = ac->loop = uv_default_loop();
	signal(SIGPIPE, SIG_IGN);
	signal(SIGABRT, SIG_IGN);
	general_loop();

	if (!parse_args(argc, argv))
		parse_configs(DEFAULT_CONF_PATH);

	parse_env(envp);
	cluster_k8s_peers_configure();
	set_workers(ac->workers);

	restore_settings();
	tls_init();
	revocation_init();

	log_init();
	{
		char *lvl = get_log_level_by_id(ac->log_level);
		char *safe_dest = NULL;
		const char *dest = "stdout";

		if (ac->log_dest && ac->log_dest[0]) {
			char *mask_password(const char *url);
			char *masked = mask_password(ac->log_dest);
			const char *src = masked ? masked : ac->log_dest;
			const char *q = strchr(src, '?');
			/* Drop query string (may hold SASL/API secrets) after userinfo redact. */
			if (q) {
				size_t n = (size_t)(q - src);
				safe_dest = malloc(n + 1);
				if (safe_dest) {
					memcpy(safe_dest, src, n);
					safe_dest[n] = '\0';
				}
				free(masked);
			} else {
				safe_dest = masked;
			}
			dest = safe_dest ? safe_dest : src;
		}
		/* Always emit so operators see effective settings even at default L_ERROR. */
		glog_force(L_INFO, "alligator: logger initialized level=%s dest=%s format=%s channels=%"PRIu64"\n",
			lvl ? lvl : "?",
			dest,
			ac->log_form == FORM_SYSLOG ? "syslog" : "plain",
			ac->log_channels ? (uint64_t)alligator_ht_count(ac->log_channels) : 0);
		free(safe_dest);
	}

	signal_listen();

	tcp_client_handler();
	udp_client_handler();
#ifdef __linux__
	icmp_client_handler();
#endif
	do_system_scrape(get_system_metrics, "systemmetrics");
	system_scrape_handler();
	process_handler();
	//unix_client_handler();
	unixgram_client_handler();
	tls_fs_handler();
	query_handler();
	postgresql_client_handler();
	cassandra_client_handler();
	mysql_client_handler();
	filetailer_crawl_handler();
	puppeteer_generator();
	chromecdp_generator();
	cluster_handler();

	//openssl_r("../trash/pfx/domain.name.pfx", "123456");

	uv_run(loop, UV_RUN_DEFAULT);
	alligator_shutdown_after_loop();
	return 0;
}
