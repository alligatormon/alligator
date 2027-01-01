cmake_minimum_required(VERSION 3.8)

set(VERSION 3.5.0)
project(alligator VERSION ${VERSION})
# Same switch for Debug, Release, RelWithDebInfo, and MinSizeRel.
# option() will not replace a value already in the cache, so an older
# configure that stored OFF used to stick for every later build type.
# The Conan toolchain sets ENABLE_BPF explicitly from the recipe `bpf` option;
# do not override that value here.
set(_BPF_HELP "Build eBPF kprobe and uprobe collectors for every build type (Linux, static libbpf + Conan elfutils, clang, bpftool, BTF)")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	set(_BPF_DEFAULT ON)
else()
	set(_BPF_DEFAULT OFF)
endif()
get_property(_bpf_help CACHE ENABLE_BPF PROPERTY HELPSTRING)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux"
		AND NOT "${CMAKE_TOOLCHAIN_FILE}" MATCHES "conan_toolchain"
		AND _bpf_help MATCHES "bpftool"
		AND NOT _bpf_help MATCHES "every build type")
	set(ENABLE_BPF ON CACHE BOOL "${_BPF_HELP}" FORCE)
endif()
unset(_bpf_help)
option(ENABLE_BPF "${_BPF_HELP}" ${_BPF_DEFAULT})
option(ENABLE_POSTGRESQL "Build PostgreSQL client and parsers" ON)
option(ENABLE_KAFKA "Build Kafka parser, consumer and log sink" ON)
option(ENABLE_SYSTEMD "Build systemd collectors" ON)
option(ENABLE_LIBVIRT "Build libvirt cadvisor collector" ON)
option(ALLIGATOR_BUILD_TESTS "Build alligator_tests" ON)
option(ALLIGATOR_SYSTEM_DEPS "Use system pkg-config libraries instead of Conan" OFF)
if(DEFINED ENV{STAGING_DIR} AND NOT "$ENV{STAGING_DIR}" STREQUAL "")
	set(ALLIGATOR_SYSTEM_DEPS ON CACHE BOOL "Use system pkg-config libraries instead of Conan" FORCE)
	set(ENABLE_BPF OFF CACHE BOOL "${_BPF_HELP}" FORCE)
	set(ENABLE_POSTGRESQL OFF CACHE BOOL "Build PostgreSQL client and parsers" FORCE)
	set(ENABLE_KAFKA OFF CACHE BOOL "Build Kafka parser, consumer and log sink" FORCE)
	set(ENABLE_SYSTEMD OFF CACHE BOOL "Build systemd collectors" FORCE)
	set(ENABLE_LIBVIRT OFF CACHE BOOL "Build libvirt cadvisor collector" FORCE)
	set(ALLIGATOR_BUILD_TESTS OFF CACHE BOOL "Build alligator_tests" FORCE)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_FIND_PACKAGE_PREFER_CONFIG TRUE)

# Conan CMakeDeps requires CMAKE_BUILD_TYPE before find_package().
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Debug CACHE STRING "Choose the type of build." FORCE)
endif()

include(FindPkgConfig)
set(CMAKE_PREFIX_PATH "${CMAKE_BINARY_DIR}/generators" ${CMAKE_PREFIX_PATH})

# Provide a default Conan toolchain only if user didn't specify one.
# This must NOT override -DCMAKE_TOOLCHAIN_FILE=... from the cmake command line.
# Prefer cmake_layout paths from `conan install .` (CI): build/<Config>/generators.
# OpenWrt SDK sets STAGING_DIR and must keep the cross toolchain.
if(NOT ALLIGATOR_SYSTEM_DEPS AND (NOT DEFINED CMAKE_TOOLCHAIN_FILE OR "${CMAKE_TOOLCHAIN_FILE}" STREQUAL ""))
	set(_alligator_conan_toolchains
		"${CMAKE_SOURCE_DIR}/build/Debug/generators/conan_toolchain.cmake"
		"${CMAKE_SOURCE_DIR}/build/Release/generators/conan_toolchain.cmake"
		"${CMAKE_SOURCE_DIR}/build/build/Debug/generators/conan_toolchain.cmake"
		"${CMAKE_SOURCE_DIR}/build/build/Release/generators/conan_toolchain.cmake"
	)
	foreach(_tc IN LISTS _alligator_conan_toolchains)
		if(EXISTS "${_tc}")
			set(CMAKE_TOOLCHAIN_FILE "${_tc}" CACHE FILEPATH "Conan Toolchain" FORCE)
			break()
		endif()
	endforeach()
	if(NOT DEFINED CMAKE_TOOLCHAIN_FILE OR "${CMAKE_TOOLCHAIN_FILE}" STREQUAL "")
		set(CMAKE_TOOLCHAIN_FILE "${CMAKE_SOURCE_DIR}/build/Debug/generators/conan_toolchain.cmake" CACHE FILEPATH "Conan Toolchain")
	endif()
endif()

# Conan generators are expected next to the conan_toolchain.cmake.
# Add that directory to CMAKE_PREFIX_PATH so find_package() can locate Config files and
# imported targets (and their include dirs).
if(EXISTS "${CMAKE_TOOLCHAIN_FILE}")
	get_filename_component(CONAN_GENERATORS_DIR "${CMAKE_TOOLCHAIN_FILE}" DIRECTORY)
	set(CMAKE_PREFIX_PATH "${CONAN_GENERATORS_DIR}" ${CMAKE_PREFIX_PATH})
endif()
function(alligator_pkgconfig_target alias pc_name)
	string(REPLACE "-" "_" _pc_var "${alias}")
	string(REPLACE ":" "_" _pc_var "${_pc_var}")
	pkg_check_modules(${_pc_var} REQUIRED IMPORTED_TARGET ${pc_name})
	if(NOT TARGET ${alias})
		add_library(${alias} INTERFACE IMPORTED)
		set_target_properties(${alias} PROPERTIES
			INTERFACE_LINK_LIBRARIES PkgConfig::${_pc_var})
	endif()
endfunction()

find_package(PkgConfig REQUIRED)
# System builds (OpenWrt SDK) resolve every library through pkg-config so the
# shared library is linked. Upstream CMake configs may expose static targets
# such as libuv::uv_a.
macro(alligator_find_package)
	if(NOT ALLIGATOR_SYSTEM_DEPS)
		find_package(${ARGV})
	endif()
endmacro()
alligator_find_package(jansson QUIET)
if(NOT TARGET jansson::jansson)
	alligator_pkgconfig_target(jansson::jansson jansson)
endif()
alligator_find_package(libuv QUIET)
if(NOT TARGET libuv::uv AND NOT TARGET libuv::uv_a AND NOT TARGET uv_a AND NOT TARGET uv)
	alligator_pkgconfig_target(libuv::uv libuv)
endif()
if(ENABLE_POSTGRESQL)
	alligator_find_package(PostgreSQL QUIET)
	if(NOT TARGET PostgreSQL::PostgreSQL)
		alligator_pkgconfig_target(PostgreSQL::PostgreSQL libpq)
	endif()
endif()
alligator_find_package(PCRE2 QUIET)
if(NOT TARGET PCRE2::8BIT)
	alligator_pkgconfig_target(PCRE2::8BIT libpcre2-8)
endif()
alligator_find_package(libuuid QUIET)
if(NOT TARGET libuuid::libuuid)
	alligator_pkgconfig_target(libuuid::libuuid uuid)
endif()
alligator_find_package(xxHash QUIET)
if(NOT TARGET xxHash::xxhash)
	alligator_pkgconfig_target(xxHash::xxhash libxxhash)
endif()
if(ENABLE_KAFKA)
	alligator_find_package(RdKafka QUIET)
	if(NOT RdKafka_FOUND AND NOT TARGET RdKafka::rdkafka)
		pkg_check_modules(RDKAFKA REQUIRED rdkafka)
		add_library(RdKafka::rdkafka INTERFACE IMPORTED)
		set_target_properties(RdKafka::rdkafka PROPERTIES
			INTERFACE_LINK_LIBRARIES "${RDKAFKA_LIBRARIES}"
			INTERFACE_INCLUDE_DIRECTORIES "${RDKAFKA_INCLUDE_DIRS}")
		if(RDKAFKA_LIBRARY_DIRS)
			set_target_properties(RdKafka::rdkafka PROPERTIES
				INTERFACE_LINK_DIRECTORIES "${RDKAFKA_LIBRARY_DIRS}")
		endif()
	endif()
endif()

# --- avrl (VRL engine): prefer submodule, fall back to sibling checkout ---
# Use CMAKE_CURRENT_SOURCE_DIR (this file lives in src/), not CMAKE_SOURCE_DIR:
# when the top-level alligator/CMakeLists.txt does add_subdirectory(src),
# CMAKE_SOURCE_DIR is the repo root and would miss src/external/avrl.
set(_avrl_candidates
	"${CMAKE_CURRENT_SOURCE_DIR}/external/avrl"
	"${CMAKE_CURRENT_SOURCE_DIR}/../../avrl"
	"${CMAKE_SOURCE_DIR}/src/external/avrl"
	"${CMAKE_SOURCE_DIR}/../avrl"
)
unset(AVRL_DIR)
foreach(_cand IN LISTS _avrl_candidates)
	if(EXISTS "${_cand}/vrl.h")
		set(AVRL_DIR "${_cand}")
		break()
	endif()
endforeach()
if(NOT AVRL_DIR)
	message(FATAL_ERROR
		"avrl not found (looked under src/external/avrl and sibling ../avrl).\n"
		"  git submodule update --init --recursive src/external/avrl\n"
		"  # or keep a sibling checkout at ../avrl")
endif()
message(STATUS "avrl sources: ${AVRL_DIR}")
alligator_find_package(OpenSSL QUIET)
if(NOT TARGET OpenSSL::SSL)
	alligator_pkgconfig_target(OpenSSL::SSL openssl)
	if(NOT TARGET OpenSSL::Crypto)
		add_library(OpenSSL::Crypto INTERFACE IMPORTED)
		set_target_properties(OpenSSL::Crypto PROPERTIES
			INTERFACE_LINK_LIBRARIES PkgConfig::OpenSSL__SSL)
	endif()
endif()
alligator_find_package(ZLIB QUIET)
if(NOT TARGET ZLIB::ZLIB)
	alligator_pkgconfig_target(ZLIB::ZLIB zlib)
endif()
option(AVRL_WITH_OPENSSL "Enable OpenSSL-backed VRL crypto functions" ON)
alligator_find_package(maxminddb CONFIG QUIET)
if(NOT maxminddb_FOUND)
	find_package(PkgConfig REQUIRED)
	pkg_check_modules(MAXMINDDB REQUIRED IMPORTED_TARGET libmaxminddb)
endif()
if(NOT TARGET maxminddb::maxminddb AND NOT TARGET maxminddb::libmaxminddb AND NOT TARGET PkgConfig::MAXMINDDB)
	message(FATAL_ERROR "libmaxminddb is required (Conan package libmaxminddb or system libmaxminddb)")
endif()
set(AVRL_ENGINE_SOURCES
	${AVRL_DIR}/value.c
	${AVRL_DIR}/pcre_wrap.c
	${AVRL_DIR}/lexer.c
	${AVRL_DIR}/parser.c
	${AVRL_DIR}/interp.c
	${AVRL_DIR}/stdlib.c
	${AVRL_DIR}/stdlib_util.c
	${AVRL_DIR}/stdlib_type.c
	${AVRL_DIR}/stdlib_string.c
	${AVRL_DIR}/stdlib_collection.c
	${AVRL_DIR}/stdlib_codec.c
	${AVRL_DIR}/stdlib_number.c
	${AVRL_DIR}/stdlib_random.c
	${AVRL_DIR}/stdlib_path.c
	${AVRL_DIR}/stdlib_parse.c
	${AVRL_DIR}/json.c
	${AVRL_DIR}/multiline.c
	${AVRL_DIR}/vrl.c
)
if(AVRL_WITH_OPENSSL)
	list(APPEND AVRL_ENGINE_SOURCES ${AVRL_DIR}/stdlib_crypto.c)
endif()
add_library(avrl_static STATIC ${AVRL_ENGINE_SOURCES})
set_target_properties(avrl_static PROPERTIES C_STANDARD 11 OUTPUT_NAME avrl)
# Own include root first so avrl's parser.h/value.h win over any alligator names.
target_include_directories(avrl_static
	PUBLIC ${AVRL_DIR}
	PRIVATE ${CMAKE_SOURCE_DIR}
)
target_link_libraries(avrl_static PUBLIC PCRE2::8BIT jansson::jansson)
if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
	# AF_INET/AF_INET6 live in <sys/socket.h>. FreeBSD's <arpa/inet.h>
	# does not pull that in (Linux glibc does).
	target_compile_options(avrl_static PRIVATE -include sys/socket.h)
endif()
if(AVRL_WITH_OPENSSL)
	target_compile_definitions(avrl_static PUBLIC AVRL_WITH_OPENSSL=1)
	if(TARGET openssl::openssl)
		target_link_libraries(avrl_static PUBLIC openssl::openssl)
	elseif(TARGET OpenSSL::Crypto)
		target_link_libraries(avrl_static PUBLIC OpenSSL::Crypto)
	elseif(TARGET OpenSSL::SSL)
		target_link_libraries(avrl_static PUBLIC OpenSSL::SSL)
	endif()
	if(APPLE)
		target_link_libraries(avrl_static PUBLIC "-framework Security" "-framework CoreFoundation")
	endif()
endif()

set(LIBUV_INCLUDE_HINTS "")
if(TARGET libuv::uv_a)
	get_target_property(LIBUV_INCLUDE_HINTS libuv::uv_a INTERFACE_INCLUDE_DIRECTORIES)
elseif(TARGET uv_a)
	get_target_property(LIBUV_INCLUDE_HINTS uv_a INTERFACE_INCLUDE_DIRECTORIES)
elseif(TARGET libuv::uv)
	get_target_property(LIBUV_INCLUDE_HINTS libuv::uv INTERFACE_INCLUDE_DIRECTORIES)
elseif(DEFINED libuv_INCLUDE_DIRS)
	set(LIBUV_INCLUDE_HINTS ${libuv_INCLUDE_DIRS})
elseif(DEFINED LIBUV_INCLUDE_DIRS)
	set(LIBUV_INCLUDE_HINTS ${LIBUV_INCLUDE_DIRS})
else()
	pkg_check_modules(LIBUV_PC libuv)
	if(LIBUV_PC_FOUND)
		set(LIBUV_INCLUDE_HINTS ${LIBUV_PC_INCLUDE_DIRS})
	endif()
endif()
if(LIBUV_INCLUDE_HINTS)
	include_directories(${LIBUV_INCLUDE_HINTS})
endif()

set(COMMON_TESTS lib${PROJECT_NAME}_tests)
set(COMMON lib${PROJECT_NAME})
set(TESTS ${PROJECT_NAME}_tests)
set(HEAD ${PROJECT_NAME})
set(CLIENT ${PROJECT_NAME}_client)
#set(JP ${PROJECT_NAME}_jp)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	set(distro "macos")
	set(disversion "local")
elseif(EXISTS "/etc/os-release")
	file(STRINGS /etc/os-release distro REGEX "^ID=")
	string(REGEX REPLACE "ID=\"(.*)\"" "\\1" distro "${distro}")
	file(STRINGS /etc/os-release disversion REGEX "^VERSION_ID=")
	string(REGEX REPLACE "VERSION_ID=\"(.*)\"" "\\1" disversion "${disversion}")
else()
	set(distro "unknown")
	set(disversion "local")
endif()
message("found ${distro}.${disversion}")

# for speed check add -H -ftime-report
# Choose an existing libuv target/library name in this toolchain.
set(LIBUV_DRIVER "")
if(TARGET libuv::uv_a)
	set(LIBUV_DRIVER "libuv::uv_a")
elseif(TARGET libuv::uv)
	set(LIBUV_DRIVER "libuv::uv")
elseif(TARGET uv_a)
	set(LIBUV_DRIVER "uv_a")
elseif(TARGET uv)
	set(LIBUV_DRIVER "uv")
elseif(DEFINED libuv_LIBRARIES AND NOT "${libuv_LIBRARIES}" STREQUAL "")
	set(LIBUV_DRIVER "${libuv_LIBRARIES}")
elseif(DEFINED LIBUV_LIBRARIES AND NOT "${LIBUV_LIBRARIES}" STREQUAL "")
	set(LIBUV_DRIVER "${LIBUV_LIBRARIES}")
elseif(LIBUV_PC_FOUND AND LIBUV_PC_LIBRARIES)
	set(LIBUV_DRIVER "${LIBUV_PC_LIBRARIES}")
endif()
if("${LIBUV_DRIVER}" STREQUAL "")
	message(FATAL_ERROR "libuv target/library was not detected. Checked: libuv::uv_a, libuv::uv, uv_a, uv, libuv_LIBRARIES, pkg-config(libuv).")
endif()

if(NOT ALLIGATOR_SYSTEM_DEPS)
IF(${distro}.${disversion} MATCHES "centos.7")
# GCC 4.8 + gnu99. Do not use clang 3.4: C11 atomics emit futex op 0x7e7f
# which kernel 3.10 rejects (ENOSYS) and the process spins. <stdatomic.h>
# is provided by common/atomic.h via __sync_fetch_and_add.
set(CMAKE_C_FLAGS "-Werror -Wall -Wno-implicit-function-declaration -Wno-char-subscripts -Wno-error=format-extra-args -Wno-error=format -Wno-variadic-macros -Wno-error=unused-result -Wno-undef -Wno-unreachable-code -O3 -std=gnu99 -pthread")
ELSEIF(${distro}.${disversion} MATCHES "centos.9")
set(CMAKE_C_COMPILER "/usr/bin/clang")
set(CMAKE_C_FLAGS "-Werror -Wall -Wno-error=unused-result -Wno-error=undef -Wno-undef -Wunreachable-code -Wno-visibility -std=gnu11 -pthread")
ELSEIF(${distro}.${disversion} MATCHES "ubuntu.16.04")
set(CMAKE_C_FLAGS "-Werror -Wall -Wno-implicit-function-declaration -Wno-char-subscripts -Wno-error=format-extra-args -Wno-error=format -Wno-variadic-macros -Wno-error=unused-result -Wundef -Wunreachable-code -O3 -std=gnu11 -pthread")
ELSEIF(${distro}.${disversion} MATCHES "ubuntu.14.04")
set(CMAKE_C_FLAGS "-Werror -Wall -Wno-implicit-function-declaration -Wno-char-subscripts -Wno-error=format-extra-args -Wno-error=format -Wno-variadic-macros -Wno-error=unused-result -Wundef -Wunreachable-code -O3 -std=gnu11 -pthread")
ELSEIF(${distro}.${disversion} MATCHES "freebsd.11")
set(CMAKE_C_FLAGS "-Werror -Wall -Wno-implicit-function-declaration -Wno-char-subscripts -Wno-error=format-extra-args -Wno-error=format -Wno-variadic-macros -Wno-error=unused-result -O3 -std=gnu11 -pthread -Wno-unused-result -Wno-strlcpy-strlcat-size")
ELSE(${distro}.${disversion} MATCHES "centos.7")
set(CMAKE_C_COMPILER "/usr/bin/clang")
set(CMAKE_C_FLAGS "-Werror -Wall -Wno-error=unused-result -Wno-error=undef -Wno-undef -Wunreachable-code -Wno-visibility -O3 -std=gnu11 -pthread")
ENDIF(${distro}.${disversion} MATCHES "centos.7")
else()
	# Keep the toolchain flags. Recent GCC defaults to gnu23, so pin gnu11.
	string(APPEND CMAKE_C_FLAGS " -std=gnu11 -pthread")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	# Clang treats undeclared strlcpy/strlcat as hard errors; some TUs never include selector.h.
	add_compile_options(-include "${CMAKE_CURRENT_SOURCE_DIR}/common/strlcpy.h")
endif()

# -DALLIGATOR_SANITIZE=address|undefined|thread
# ASan does not initialize on this macOS toolchain (sanitizer_malloc_mac.inc).
# Use a Linux builder. `alligator_tests pass` keeps stderr when a sanitizer
# environment variable is set, so the report is not redirected to /dev/null.
set(ALLIGATOR_SANITIZE "" CACHE STRING "Compiler sanitizer to link (address, undefined, thread)")
if(ALLIGATOR_SANITIZE)
	message(STATUS "Sanitizer: ${ALLIGATOR_SANITIZE}")
	add_compile_options(-fsanitize=${ALLIGATOR_SANITIZE} -fno-omit-frame-pointer -g)
	add_link_options(-fsanitize=${ALLIGATOR_SANITIZE})
endif()
if(NOT ALLIGATOR_SYSTEM_DEPS)
	include_directories(/usr/include)
	include_directories(/usr/local/include)
	if(ENABLE_POSTGRESQL)
		include_directories(/usr/include/postgresql)
	endif()
	include_directories(/var/lib/smartmontools/drivedb/)
	include_directories(/usr/share/smartmontools/)
	include_directories(/usr/include/zookeeper/)
	include_directories(/usr/include/libnl3)
	include_directories(/usr/local/include/)
endif()
include_directories(external/picohttpparser)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	include_directories(external/libfyaml/include/)
endif()
if(NOT ALLIGATOR_SYSTEM_DEPS)
	include_directories(external/libatasmart/)
endif()
include_directories(${PROJECT_SOURCE_DIR})

if(NOT ALLIGATOR_SYSTEM_DEPS)
	link_directories(/usr/local/lib64/)
	link_directories(/usr/local/lib/)
	link_directories(/usr/lib/x86_64-linux-gnu/)
	link_directories(/usr/local/lib64/)
	link_directories(external/libatasmart/.libs/)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	link_directories(external/libfyaml/src/.libs/)
endif()
link_directories(external/picohttpparser/)

set(STATIC_FILES
	events/uv_alloc.c
	events/a_signal.c
	events/debug.c
	events/server.c
	events/client.c
	events/proxy.c
	events/process.c
	events/unix_server.c
	events/unixgram.c
	events/udp.c
	events/icmp.c
	events/general.c
	events/filetailer.c
	events/kmsg.c
	events/fs_write.c
	events/fs_read.c
	events/system_scrape.c
	events/fragmentation.c
	events/access.c
	events/metrics.c
	events/context_arg.c
	events/threads.c
	events/tls.c
	events/future.c
	resolver/dns.c
	resolver/resolver.c
	resolver/udp.c
	resolver/tcp.c
	resolver/internal.c
	resolver/get.c
	resolver/parser.c
	resolver/getaddrinfo.c
	parsers/dummy.c
	parsers/pushgateway.c
	parsers/pushgateway_proto.c
	parsers/multiparser.c
	parsers/multicollector.c
	parsers/clickhouse.c
	parsers/aerospike.c
	parsers/redis.c
	parsers/sentinel.c
	parsers/memcached.c
	parsers/beanstalkd.c
	parsers/zookeeper.c
	parsers/gearmand.c
	parsers/haproxy.c
	parsers/http_proto.c
	parsers/uwsgi.c
	parsers/php-fpm.c
	parsers/eventstore.c
	parsers/flower.c
	parsers/nats.c
	parsers/riak.c
	parsers/rabbitmq.c
	parsers/opentsdb.c
	parsers/powerdns.c
	parsers/log.c
	parsers/elasticsearch.c
	parsers/dynatrace.c
	parsers/otlp.c
	parsers/otlp_traces.c
	parsers/otlp_grpc.c
	parsers/nginx_upstream_check.c
	parsers/nginx.c
	parsers/fail2ban.c
	parsers/chrony.c
	parsers/frr.c
	parsers/postfix.c
	parsers/monit.c
	parsers/rsyslog_impstats.c
	parsers/gdnsd.c
	parsers/syslog-ng.c
	parsers/consul.c
	parsers/nifi.c
	parsers/varnish.c
	parsers/json.c
	parsers/hadoop.c
	parsers/unbound.c
	parsers/solr.c
	parsers/ntpd.c
	parsers/ipmi.c
	parsers/snmp.c
	parsers/snmp_mib.c
	parsers/mysql.c
	parsers/mysql2.c
	parsers/tftp.c
	parsers/squid.c
	parsers/patroni.c
	parsers/lighttpd.c
	parsers/httpd.c
	parsers/nsd.c
	parsers/openvpn.c
	parsers/openclaw.c
	parsers/opennebula.c
	parsers/supervisor.c
	parsers/openstack.c
	parsers/named.c
	parsers/dnsmasq.c
	parsers/freeradius.c
	parsers/ldap.c
	parsers/kubernetes.c
	parsers/kubernetes_common.c
	parsers/kubernetes_operator.c
	parsers/kubernetes_watch.c
	parsers/kubeconfig.c
	parsers/couchdb.c
	parsers/couchbase.c
	parsers/druid.c
	parsers/mogilefs.c
	parsers/moosefs.c
	parsers/rpm.c
	parsers/firewall.c
	parsers/mongodb.c
	parsers/mongodb_wire_client.c
	parsers/mongodb_wire_bson.c
	parsers/bson.c
	parsers/cassandra.c
	parsers/cassandra2.c
	parsers/jmx.c
	parsers/jmx_rmi.c
	parsers/jmx_conf.c
	parsers/keepalived.c
	parsers/lang.c
	parsers/nvidia-smi.c
	parsers/auditd.c
	parsers/wazuh.c
	amtail/amtail.c
	amtail/push.c
	amtail/del.c
	vrl/vrl.c
	vrl/vrl_dns.c
	vrl/vrl_http.c
	vrl/vrl_enrich.c
	vrl/vrl_secret.c
	vrl/push.c
	vrl/del.c
	external/amtail/amtail_pcre.c
	external/amtail/compile.c
	external/amtail/file.c
	external/amtail/generator.c
	external/amtail/lex.c
	external/amtail/parser.c
	external/amtail/variables.c
	external/amtail/vm.c
	scheduler/influxdb.c
	scheduler/handler.c
	scheduler/push.c
	scheduler/get.c
	scheduler/del.c
	common/selector.c
	common/numeric.c
	common/rtime.c
	common/validator.c
	common/base64.c
	common/http.c
	common/http2_grpc.c
	common/http2_server.c
	common/gzip.c
	common/http_entrypoint.c
	common/protobuf_wire.c
	common/url.c
	common/aggregator.c
	common/json_query.c
	common/pcre_parser.c
	common/pcre2_local.c
	common/multiline.c
	common/xml.c
	mapping/mapping.c
	common/netlib.c
	common/deb.c
	common/mkdirp.c
	common/yaml.c
	common/file_stat.c
	common/crc32.c
	common/murmurhash.c
	common/xxh.c
	common/lcrypto.c
	common/revocation.c
	common/units.c
	common/logs.c
	common/log_spool.c
	common/log_tcp.c
	common/log_http.c
	common/log_elastic.c
	common/log_jansson.c
	common/log_json.c
	common/patricia.c
	common/auth.c
	common/authorize.c
	common/http_limit.c
	smart/smart.c
	smart/drivedb.c
	x509/pem_check.c
	x509/push.c
	x509/del.c
	puppeteer/puppeteer.c
	common/ws.c
	events/ws_client.c
	chromecdp/chromecdp.c
	chromecdp/cdp.c
	chromecdp/target.c
	query/query.c
	query/push.c
	query/del.c
	query/get.c
	query/promql.c
	grok/grok.c
	grok/push.c
	grok/del.c
	grok/get.c
	action/action.c
	action/push.c
	action/del.c
	action/get.c
	probe/probe.c
	probe/grpc.c
	cluster/type.c
	cluster/del.c
	cluster/get.c
	cluster/push.c
	cluster/pass.c
	cluster/api.c
	cluster/sync.c
	cluster/k8s_peers.c
	cluster/handler.c
	cluster/later.c
	router/stat.c
	router/probe.c
	router/json.c
	router/dsv.c
	router/conf.c
	router/oplog.c
	router/sharedlock.c
	router/labels_cache.c
	router/resolver.c
	api/api_router.c
	api/api_v1.c
	common/entrypoint.c
	common/pw.c
	common/stop.c
	common/ac_free.c
	config/env.c
	config/parser.c
	config/plain.c
	mapping/type.c
	config/get.c
	dynconf/sd.c
	lang/lang.c
	lang/so.c
	lang/push.c
	lang/del.c
	system/common.c
	system/nvme.c
	system/freebsd.c
	system/freebsd/sysctl.c
	system/freebsd/services.c
	system/freebsd/packages.c
	system/freebsd/process.c
	system/freebsd/base.c
	system/freebsd/network.c
	system/freebsd/sockets.c
	system/freebsd/disk.c
	system/macosx.c
	system/macosx/sysctl.c
	system/macosx/services.c
	system/macosx/process.c
	system/macosx/base.c
	system/macosx/network.c
	system/macosx/sockets.c
	system/macosx/disk.c
	system/macosx/gpu.c
	system/macosx/packages.c
	system/bsd/firewall.c
	system/smbios.c
	system/linux.c
	system/linux/ipmi.c
	system/linux/nvml.c
	system/linux/dcgm.c
	system/linux/amdgpu.c
	system/linux/ipset.c
	system/linux/cpu.c
	system/linux/process.c
	system/linux/sysctl.c
	system/linux/conntrack.c
	system/linux/sockets.c
	system/linux/memory.c
	system/linux/nftables.c
	system/linux/distribution_name.c
	system/linux/interrupts.c
	system/linux/power_supply.c
	system/linux/pressure.c
	system/linux/perf_events.c
	system/linux/perf_functions.c
	system/linux/memory_bandwidth.c
	system/linux/proc_net.c
	system/linux/wireguard.c
	system/linux/ethtool.c
	system/linux/nfs_mountstats.c
	system/linux/wifi.c
	system/linux/zfs.c
	system/linux/zram.c
	system/linux/vm_stats.c
	system/linux/host_misc.c
	system/linux/disk_sysfs.c
	system/linux/fabric_sysfs.c
	system/linux/qdisc.c
	system/linux/dcb.c
	system/linux/disk.c
	system/linux/network.c
	system/fdescriptors.c
	modules/modules.c
	metric/expiretree.c
	metric/labels.c
	metric/metrictree.c
	metric/percentile_heap.c
	metric/metric_dump.c
	metric/query.c
	metric/namespace.c
	metric/serializer.c
	metric/transform.c
	metric/filter.c
	#metric/influxdb.c
	cadvisor/run.c
	cadvisor/ns.c
	cadvisor/metrics.c
	cadvisor/parsers.c
	cadvisor/perf_resctrl.c
	dstructures/uv_cache.c
	dstructures/queue.c
	dstructures/ht.c
	dstructures/maglev.c
	dstructures/tommy.c
	dstructures/tommyds/tommyds/tommyhashdyn.c
	dstructures/tommyds/tommyds/tommylist.c
	dstructures/tommyds/tommyds/tommyhash.c
	dstructures/ngram/ngram.c
	bpf/bpf_logic.c
	bpf/bpf_plain.c
	bpf/bpf_state.c
	bpf/bpf_loader_stub.c
)

set(_LINUX_SYSTEM_SOURCES
	system/linux.c
	system/linux/ipmi.c
	system/linux/ipset.c
	system/linux/cpu.c
	system/linux/process.c
	system/linux/sysctl.c
	system/linux/conntrack.c
	system/linux/sockets.c
	system/linux/memory.c
	system/linux/nftables.c
	system/linux/distribution_name.c
	system/linux/interrupts.c
	system/linux/power_supply.c
	system/linux/pressure.c
	system/linux/perf_events.c
	system/linux/memory_bandwidth.c
	system/linux/proc_net.c
	system/linux/wireguard.c
	system/linux/ethtool.c
	system/linux/nfs_mountstats.c
	system/linux/wifi.c
	system/linux/zfs.c
	system/linux/zram.c
	system/linux/vm_stats.c
	system/linux/host_misc.c
	system/linux/disk_sysfs.c
	system/linux/fabric_sysfs.c
	system/linux/qdisc.c
	system/linux/dcb.c
	system/linux/disk.c
	system/linux/network.c
)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
	list(REMOVE_ITEM STATIC_FILES ${_LINUX_SYSTEM_SOURCES})
endif()
set(_FREEBSD_SYSTEM_SOURCES
	system/freebsd.c
	system/freebsd/sysctl.c
	system/freebsd/services.c
	system/freebsd/packages.c
	system/freebsd/process.c
	system/freebsd/base.c
	system/freebsd/network.c
	system/freebsd/sockets.c
	system/freebsd/disk.c
)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
	list(REMOVE_ITEM STATIC_FILES ${_FREEBSD_SYSTEM_SOURCES})
endif()
set(_DARWIN_SYSTEM_SOURCES
	system/macosx.c
	system/macosx/sysctl.c
	system/macosx/services.c
	system/macosx/process.c
	system/macosx/base.c
	system/macosx/network.c
	system/macosx/sockets.c
	system/macosx/disk.c
	system/macosx/packages.c
)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	list(REMOVE_ITEM STATIC_FILES ${_DARWIN_SYSTEM_SOURCES})
endif()

if(ENABLE_POSTGRESQL)
	list(APPEND STATIC_FILES parsers/postgresql.c)
else()
	add_compile_definitions(ALLIGATOR_NO_POSTGRESQL)
endif()
if(ENABLE_KAFKA)
	list(APPEND STATIC_FILES events/kafka_consumer.c parsers/kafka.c common/log_kafka.c)
else()
	add_compile_definitions(ALLIGATOR_NO_KAFKA)
endif()
if(NOT ENABLE_POSTGRESQL OR NOT ENABLE_KAFKA OR NOT ENABLE_LIBVIRT OR NOT ENABLE_SYSTEMD)
	list(APPEND STATIC_FILES optional_stubs.c)
endif()

set(SYSTEMD_FILES "")
if(ENABLE_SYSTEMD AND CMAKE_SYSTEM_NAME MATCHES "Linux")
	message("found ${SYSTEMD_FOUND}.${SYSTEMD_VERSION}")
	if(${distro} MATCHES "centos")
		pkg_check_modules(SYSTEMD "systemd" REQUIRED)
	else()
		pkg_check_modules(SYSTEMD "libsystemd" REQUIRED)
	endif()
	if(SYSTEMD_FOUND)
		if(${SYSTEMD_VERSION} VERSION_LESS 221)
			set(SYSTEMD_FILES system/linux/systemd.c)
		else()
			set(SYSTEMD_FILES system/linux/systemd-sdbus.c)
		endif()
	endif()
elseif(CMAKE_SYSTEM_NAME MATCHES "Linux")
	add_compile_definitions(ALLIGATOR_NO_SYSTEMD)
endif()

if(ALLIGATOR_SYSTEM_DEPS OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/picohttpparser/libpicohttpparser.a")
	add_library(picohttpparser STATIC external/picohttpparser/picohttpparser.c)
	set(ALLIGATOR_EXTERNAL_STATIC_LIBS picohttpparser)
else()
	set(ALLIGATOR_EXTERNAL_STATIC_LIBS libpicohttpparser.a)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	if(ALLIGATOR_SYSTEM_DEPS OR NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/external/libfyaml/src/.libs/libfyaml.a")
		set(_alligator_saved_shared "${BUILD_SHARED_LIBS}")
		set(BUILD_SHARED_LIBS OFF)
		add_subdirectory(external/libfyaml EXCLUDE_FROM_ALL)
		set(BUILD_SHARED_LIBS "${_alligator_saved_shared}")
		# libfyaml bundles an old xxhash. Rename its symbols like
		# external/conanfile.py does, so they do not clash with libxxhash.
		foreach(_xxh_bits 32 64 128 256)
			foreach(_xxh_fn "" _createState _freeState _reset _update _digest)
				target_compile_definitions(fyaml PRIVATE
					XXH${_xxh_bits}${_xxh_fn}=libfyaml_XXH${_xxh_bits}${_xxh_fn})
			endforeach()
		endforeach()
		list(APPEND ALLIGATOR_EXTERNAL_STATIC_LIBS fyaml)
	else()
		list(APPEND ALLIGATOR_EXTERNAL_STATIC_LIBS libfyaml.a)
	endif()
endif()
set(ALLIGATOR_COMMON_LIBS
	# Use PCRE2::8BIT (not PCRE2::POSIX): the POSIX wrapper's regcomp/regexec
	# collide with libc on Linux.
	jansson::jansson PCRE2::8BIT libuuid::libuuid
	xxHash::xxhash ${LIBUV_DRIVER}
	${ALLIGATOR_EXTERNAL_STATIC_LIBS} avrl_static
	ZLIB::ZLIB
)
if(ENABLE_POSTGRESQL)
	list(APPEND ALLIGATOR_COMMON_LIBS PostgreSQL::PostgreSQL)
endif()
if(ENABLE_KAFKA)
	list(APPEND ALLIGATOR_COMMON_LIBS RdKafka::rdkafka)
endif()
if(TARGET maxminddb::maxminddb)
	list(APPEND ALLIGATOR_COMMON_LIBS maxminddb::maxminddb)
elseif(TARGET maxminddb::libmaxminddb)
	list(APPEND ALLIGATOR_COMMON_LIBS maxminddb::libmaxminddb)
else()
	list(APPEND ALLIGATOR_COMMON_LIBS PkgConfig::MAXMINDDB)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	if(ENABLE_LIBVIRT)
		list(APPEND STATIC_FILES cadvisor/libvirt.c)
	else()
		add_compile_definitions(ALLIGATOR_NO_LIBVIRT)
	endif()
	# glibc < 2.38 (and musl historically) lack strlcpy/strlcat; provide OpenBSD copies.
	include(CheckSymbolExists)
	set(CMAKE_REQUIRED_DEFINITIONS -D_DEFAULT_SOURCE)
	check_symbol_exists(strlcpy "string.h" ALLIGATOR_HAVE_STRLCPY)
	check_symbol_exists(strlcat "string.h" ALLIGATOR_HAVE_STRLCAT)
	unset(CMAKE_REQUIRED_DEFINITIONS)
	if(NOT ALLIGATOR_HAVE_STRLCPY)
		list(APPEND STATIC_FILES common/strlcpy.c)
	endif()
	if(NOT ALLIGATOR_HAVE_STRLCAT)
		list(APPEND STATIC_FILES common/strlcat.c)
	endif()
endif()

if(ENABLE_BPF)
	if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
		message(FATAL_ERROR "ENABLE_BPF requires Linux")
	endif()
	pkg_check_modules(LIBBPF REQUIRED libbpf)
	# The collectors use libbpf >= 1.0 API (bpf_map__update_elem,
	# bpf_program__set_autoattach, LIBBPF_OPTS). Ubuntu 22.04 ships 0.5.0, so say
	# that explicitly instead of drowning in implicit-declaration errors.
	if(LIBBPF_VERSION AND LIBBPF_VERSION VERSION_LESS "1.0")
		message(FATAL_ERROR
			"ENABLE_BPF requires libbpf >= 1.0, found ${LIBBPF_VERSION}. "
			"Ubuntu 22.04 (jammy) ships libbpf 0.5.0: build with -DENABLE_BPF=OFF, "
			"or install a newer libbpf.")
	endif()
	# Static libbpf.a from the system; libelf (+ zlib) from Conan elfutils/0.195.
	# Shared /lib64/libbpf.so.1 is not linked.
	find_library(LIBBPF_A NAMES libbpf.a PATHS ${LIBBPF_LIBRARY_DIRS} NO_DEFAULT_PATH)
	if(NOT LIBBPF_A)
		find_library(LIBBPF_A NAMES libbpf.a)
	endif()
	if(NOT LIBBPF_A)
		message(FATAL_ERROR
			"ENABLE_BPF requires static libbpf.a (found '${LIBBPF_A}'). "
			"Install a static libbpf package or pass -DENABLE_BPF=OFF.")
	endif()
	find_package(elfutils REQUIRED CONFIG)
	if(NOT TARGET elfutils::libelf)
		message(FATAL_ERROR
			"ENABLE_BPF requires Conan package elfutils (target elfutils::libelf). "
			"Run conan install on Linux, or pass -DENABLE_BPF=OFF.")
	endif()
	# IMPORTED + INTERFACE_LINK_LIBRARIES keeps static link order: libbpf → libelf → zlib.
	add_library(libbpf_static STATIC IMPORTED GLOBAL)
	set_target_properties(libbpf_static PROPERTIES
		IMPORTED_LOCATION "${LIBBPF_A}"
		INTERFACE_LINK_LIBRARIES "elfutils::libelf"
	)
	set(LIBBPF_LINK_LIBS libbpf_static)
	message(STATUS "libbpf: static ${LIBBPF_A} + Conan elfutils::libelf")
	find_program(BPF_CLANG clang REQUIRED)
	find_program(BPFTOOL bpftool REQUIRED)
	if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
		set(BPF_TARGET_DEFINE __TARGET_ARCH_arm64)
	else()
		set(BPF_TARGET_DEFINE __TARGET_ARCH_x86)
	endif()
	set(BPF_GEN_DIR ${CMAKE_CURRENT_BINARY_DIR}/bpf)
	set(BPF_SCRIPT_DIR ${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/bpf)
	file(MAKE_DIRECTORY ${BPF_GEN_DIR} ${BPF_SCRIPT_DIR})
	# An in-source cmake used to write these next to bpf_loader.c. A quoted
	# include then prefers that stale header over ${BPF_GEN_DIR}.
	file(GLOB _bpf_stale
		"${CMAKE_CURRENT_SOURCE_DIR}/bpf/*.skel.h"
		"${CMAKE_CURRENT_SOURCE_DIR}/bpf/*.bpf.o"
		"${CMAKE_CURRENT_SOURCE_DIR}/bpf/vmlinux.h")
	if(_bpf_stale)
		message(STATUS "Removing stale BPF outputs from src/bpf")
		file(REMOVE ${_bpf_stale})
	endif()
	set(BPF_VMLINUX ${BPF_GEN_DIR}/vmlinux.h)
	# Do not redirect with ">" inside COMMAND. The Makefile generator escapes it,
	# and the shell then creates a file whose name has a leading space.
	file(WRITE ${BPF_SCRIPT_DIR}/dump_btf.cmake
"if(NOT DEFINED BPFTOOL OR NOT DEFINED OUT)
  message(FATAL_ERROR \"dump_btf.cmake needs BPFTOOL and OUT\")
endif()
execute_process(
  COMMAND \${BPFTOOL} btf dump file /sys/kernel/btf/vmlinux format c
  OUTPUT_FILE \${OUT}
  RESULT_VARIABLE _bpf_rc
)
if(NOT _bpf_rc EQUAL 0)
  message(FATAL_ERROR \"bpftool btf dump failed (\${_bpf_rc})\")
endif()
")
	add_custom_command(
		OUTPUT ${BPF_VMLINUX}
		COMMAND ${CMAKE_COMMAND} -E make_directory ${BPF_GEN_DIR}
		COMMAND ${CMAKE_COMMAND} -DBPFTOOL=${BPFTOOL} -DOUT=${BPF_VMLINUX} -P ${BPF_SCRIPT_DIR}/dump_btf.cmake
		VERBATIM
	)
	set(BPF_PROG_NAMES generic sched block tcp process dns udp mem softirq netdrop cfs)
	execute_process(COMMAND grep -q trace_event_raw_contention_begin /sys/kernel/btf/vmlinux
		RESULT_VARIABLE BPF_LOCK_GREP)
	if(BPF_LOCK_GREP EQUAL 0)
		list(APPEND BPF_PROG_NAMES lock)
	else()
		set(BPF_NO_LOCK_DEF 1)
	endif()
	set(BPF_SKEL_HDRS "")
	foreach(prog IN LISTS BPF_PROG_NAMES)
		set(prog_src ${CMAKE_CURRENT_SOURCE_DIR}/bpf/progs/${prog}.bpf.c)
		set(prog_obj ${BPF_GEN_DIR}/${prog}.bpf.o)
		set(prog_skel ${BPF_GEN_DIR}/${prog}.skel.h)
		add_custom_command(
			OUTPUT ${prog_obj}
			COMMAND ${BPF_CLANG} -g -O2 -w -target bpf -D${BPF_TARGET_DEFINE} -D__BPF_PROG__
				-I${BPF_GEN_DIR}
				-I${CMAKE_CURRENT_SOURCE_DIR}/bpf
				-I${CMAKE_CURRENT_SOURCE_DIR}/bpf/progs
				-c ${prog_src} -o ${prog_obj}
			DEPENDS ${prog_src} ${BPF_VMLINUX} ${CMAKE_CURRENT_SOURCE_DIR}/bpf/bpf_types.h ${CMAKE_CURRENT_SOURCE_DIR}/bpf/progs/map_help.h
		)
		add_custom_command(
			OUTPUT ${prog_skel}
			COMMAND ${CMAKE_COMMAND} -DBPFTOOL=${BPFTOOL} -DIN=${prog_obj} -DOUT=${prog_skel} -P ${BPF_SCRIPT_DIR}/gen_skel.cmake
			DEPENDS ${prog_obj}
			VERBATIM
		)
		list(APPEND BPF_SKEL_HDRS ${prog_skel})
	endforeach()
	list(REMOVE_ITEM STATIC_FILES bpf/bpf_loader_stub.c)
	list(APPEND STATIC_FILES bpf/bpf_loader.c)
	set_property(SOURCE bpf/bpf_loader.c PROPERTY OBJECT_DEPENDS ${BPF_SKEL_HDRS})
	file(WRITE ${BPF_SCRIPT_DIR}/gen_skel.cmake
"if(NOT DEFINED BPFTOOL OR NOT DEFINED IN OR NOT DEFINED OUT)
  message(FATAL_ERROR \"gen_skel.cmake needs BPFTOOL, IN, and OUT\")
endif()
execute_process(
  COMMAND \${BPFTOOL} gen skeleton \${IN}
  OUTPUT_FILE \${OUT}
  RESULT_VARIABLE _bpf_rc
)
if(NOT _bpf_rc EQUAL 0)
  message(FATAL_ERROR \"bpftool gen skeleton failed (\${_bpf_rc})\")
endif()
")
	add_custom_target(bpf_generated DEPENDS ${BPF_VMLINUX} ${BPF_SKEL_HDRS})
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	if(ALLIGATOR_SYSTEM_DEPS)
		pkg_check_modules(ATASMART REQUIRED IMPORTED_TARGET libatasmart)
		list(APPEND ALLIGATOR_COMMON_LIBS PkgConfig::ATASMART)
	else()
		list(APPEND ALLIGATOR_COMMON_LIBS libatasmart.a -ludev)
	endif()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "FreeBSD")
	list(APPEND ALLIGATOR_COMMON_LIBS kvm util geom devstat jail m)
endif()
add_library(${COMMON} STATIC ${STATIC_FILES} ${SYSTEMD_FILES})
if(TARGET fyaml)
	add_dependencies(${COMMON} fyaml)
endif()
if(TARGET picohttpparser)
	add_dependencies(${COMMON} picohttpparser)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	# Files that define _XOPEN_SOURCE still need BSD/network types (u_short, etc.).
	target_compile_definitions(${COMMON} PRIVATE _DARWIN_C_SOURCE)
endif()
target_link_libraries(${COMMON} PUBLIC ${ALLIGATOR_COMMON_LIBS})
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	target_link_libraries(${COMMON} PUBLIC "-framework IOKit" "-framework CoreFoundation")
endif()
add_executable(${HEAD} main.c)
configure_file(alligator_template.h ${CMAKE_SOURCE_DIR}/alligator_version.h)

if(ALLIGATOR_BUILD_TESTS)
add_library(${COMMON_TESTS} STATIC ${STATIC_FILES} ${SYSTEMD_FILES})
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	target_compile_definitions(${COMMON_TESTS} PRIVATE _DARWIN_C_SOURCE)
endif()
target_link_libraries(${COMMON_TESTS} PUBLIC ${ALLIGATOR_COMMON_LIBS})
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	target_link_libraries(${COMMON_TESTS} PUBLIC "-framework IOKit" "-framework CoreFoundation")
endif()
endif()
if(ENABLE_BPF)
	target_include_directories(${COMMON} BEFORE PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/bpf)
	target_include_directories(${COMMON} PRIVATE ${LIBBPF_INCLUDE_DIRS})
	target_compile_definitions(${COMMON} PRIVATE ENABLE_BPF)
	target_link_libraries(${COMMON} PUBLIC ${LIBBPF_LINK_LIBS})
	if(ALLIGATOR_BUILD_TESTS)
		target_include_directories(${COMMON_TESTS} BEFORE PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/bpf)
		target_include_directories(${COMMON_TESTS} PRIVATE ${LIBBPF_INCLUDE_DIRS})
		target_compile_definitions(${COMMON_TESTS} PRIVATE ENABLE_BPF)
		target_link_libraries(${COMMON_TESTS} PUBLIC ${LIBBPF_LINK_LIBS})
	endif()
	if(BPF_NO_LOCK_DEF)
		target_compile_definitions(${COMMON} PRIVATE BPF_NO_LOCK)
		if(ALLIGATOR_BUILD_TESTS)
			target_compile_definitions(${COMMON_TESTS} PRIVATE BPF_NO_LOCK)
		endif()
	endif()
	add_dependencies(${COMMON} bpf_generated)
	if(ALLIGATOR_BUILD_TESTS)
		add_dependencies(${COMMON_TESTS} bpf_generated)
		add_executable(bpf_attach_test tests/bpf_attach.c)
		target_include_directories(bpf_attach_test BEFORE PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/bpf)
		target_include_directories(bpf_attach_test PRIVATE ${LIBBPF_INCLUDE_DIRS})
		target_compile_definitions(bpf_attach_test PRIVATE ENABLE_BPF)
		target_link_libraries(bpf_attach_test ${COMMON} -Wl,--no-as-needed dl jansson::jansson ${LIBBPF_LINK_LIBS})
		if(ENABLE_SYSTEMD)
			target_link_libraries(bpf_attach_test systemd)
		endif()
		if(ENABLE_POSTGRESQL)
			target_link_libraries(bpf_attach_test PostgreSQL::PostgreSQL)
		endif()
	endif()
endif()

if(ALLIGATOR_BUILD_TESTS)
set_property(TARGET ${COMMON_TESTS} PROPERTY POSITION_INDEPENDENT_CODE ON)
add_executable(${TESTS} tests/unit2/tests.c)
set_property(TARGET ${TESTS} PROPERTY POSITION_INDEPENDENT_CODE ON)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_link_libraries(${TESTS} ${COMMON_TESTS} -Wl,--no-as-needed dl jansson::jansson)
	if(ENABLE_SYSTEMD)
		target_link_libraries(${TESTS} systemd)
	endif()
	if(ENABLE_BPF)
		target_link_libraries(${TESTS} ${LIBBPF_LINK_LIBS})
	endif()
else()
	target_link_libraries(${TESTS} ${COMMON_TESTS} jansson::jansson)
endif()
# Parser tests + long main() chains can sit near the default stack limit; JSON L_DEBUG would
# still push va_list frames. Reserve a larger main thread stack for the test binary only.
IF(${CMAKE_SYSTEM_NAME} MATCHES "Linux")
	target_link_options(${TESTS} PRIVATE "LINKER:-z,stack-size=0x4000000")
ENDIF()
IF(${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
	target_link_options(${TESTS} PRIVATE "LINKER:-stack_size,0x4000000")
ENDIF()
add_test(Test1 "build/alligator_tests" ".")
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ALLIGATOR_SYSTEM_DEPS)
	add_custom_command(TARGET ${COMMON} POST_BUILD COMMAND mkdir -p /var/lib/alligator/)
	add_custom_command(TARGET ${COMMON} POST_BUILD COMMAND cp ../puppeteer/puppeteer-alligator.js /var/lib/alligator/puppeteer-alligator.js)
	add_custom_command(TARGET ${COMMON} POST_BUILD WORKING_DIRECTORY ../lang/parseJks COMMAND go build -o /var/lib/alligator/parseJks.so -buildmode=c-shared cmd/parseJks/main.go)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	set(ALLIGATOR_VARLIB "${CMAKE_BINARY_DIR}/var/lib/alligator")
	add_custom_command(TARGET ${COMMON} POST_BUILD COMMAND ${CMAKE_COMMAND} -E make_directory "${ALLIGATOR_VARLIB}")
	add_custom_command(TARGET ${COMMON} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy "${CMAKE_SOURCE_DIR}/puppeteer/puppeteer-alligator.js" "${ALLIGATOR_VARLIB}/puppeteer-alligator.js")
endif()

set_target_properties(${HEAD} PROPERTIES C_STANDARD 11)
# RPM checks reject absolute/build/local RUNPATH values in installed binaries.
# Keep runtime lookup clean for packaged artifacts.
set_target_properties(${HEAD} PROPERTIES
	SKIP_BUILD_RPATH TRUE
	BUILD_WITH_INSTALL_RPATH FALSE
	INSTALL_RPATH ""
	INSTALL_RPATH_USE_LINK_PATH FALSE
)
if(ALLIGATOR_BUILD_TESTS)
set_target_properties(${TESTS} PROPERTIES
	SKIP_BUILD_RPATH TRUE
	BUILD_WITH_INSTALL_RPATH FALSE
	INSTALL_RPATH ""
	INSTALL_RPATH_USE_LINK_PATH FALSE
)
IF(CMAKE_C_COMPILER_ID MATCHES "Clang" AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 3.8)
set_target_properties(${TESTS} PROPERTIES
    COMPILE_FLAGS "-fprofile-instr-generate -fcoverage-mapping"
    LINK_FLAGS "-fprofile-instr-generate"
)
set_target_properties(${COMMON_TESTS} PROPERTIES
    COMPILE_FLAGS "-fprofile-instr-generate -fcoverage-mapping"
    LINK_FLAGS "-fprofile-instr-generate"
)
# to check coverage report use the: ./build/alligator_tests pass; llvm-profdata merge -sparse default.profraw -o default.profdata; llvm-cov report -instr-profile=default.profdata build/alligator_tests
ENDIF()
endif()

IF(${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
	target_link_libraries(${HEAD} ${COMMON} uv_a jansson libpq.a libpgcommon.a libpgport.a libxxhash.a)
ENDIF(${CMAKE_SYSTEM_NAME} MATCHES "Darwin")
IF(${CMAKE_SYSTEM_NAME} MATCHES "FreeBSD")
	target_link_libraries(${HEAD} ${COMMON} uv_a libm.a kvm util geom libdevstat.a libjansson.a libpcre2-8.a libjail.a picohttpparser.a libpq.a libpgcommon.a libpgport.a libxxhash.a)
ENDIF(${CMAKE_SYSTEM_NAME} MATCHES "FreeBSD")
IF(${CMAKE_SYSTEM_NAME} MATCHES "Linux")
	target_link_libraries(${HEAD} ${COMMON} -Wl,--no-as-needed dl jansson::jansson)
	if(ENABLE_SYSTEMD)
		target_link_libraries(${HEAD} systemd)
	endif()
	if(ENABLE_POSTGRESQL)
		target_link_libraries(${HEAD} PostgreSQL::PostgreSQL)
	endif()
	if(ENABLE_BPF)
		target_link_libraries(${HEAD} ${LIBBPF_LINK_LIBS})
	endif()
ENDIF(${CMAKE_SYSTEM_NAME} MATCHES "Linux")

#add_executable(${JP} json_parser.c)
#target_link_libraries(${JP} ${COMMON} jansson)

function(add_include_flags include_flags_var)
    set(result "")
    foreach(dir ${ARGN})
        list(APPEND result "-I${dir}")
    endforeach()
    set(${include_flags_var} "${result}" PARENT_SCOPE)
endfunction()
add_include_flags(include_flags ${CMAKE_INCLUDE_PATH})


include_directories(external/picohttpparser)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	include_directories(external/libfyaml/include/)
endif()
if(NOT ALLIGATOR_SYSTEM_DEPS)
	include_directories(external/libatasmart/)
endif()
include_directories(${CMAKE_CURRENT_BINARY_DIR})


get_target_property(SRCs ${HEAD} SOURCES)
#add_custom_target(${HEAD}_analyze COMMAND clang ${CMAKE_C_FLAGS} -I. -I/usr/include/x86_64-linux-gnu/ -Iexternal/picohttpparser -Iexternal/libhv/protocol/ -Iexternal/libhv/include/hv -Iexternal/libatasmart/ ${include_flags} --analyze;-Xanalyzer;-analyzer-output=text ${STATIC_FILES})
add_custom_target(${HEAD}_analyze
	COMMAND clang-tidy
		-p=${CMAKE_BINARY_DIR}
		--config-file=${CMAKE_CURRENT_SOURCE_DIR}/.clang-tidy.analyze
		${SRCs} ${STATIC_FILES}
	WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)

add_custom_target(${HEAD}_lint
	COMMAND clang-tidy
		-p=${CMAKE_BINARY_DIR}
		--config-file=${CMAKE_CURRENT_SOURCE_DIR}/.clang-tidy.lint
		${SRCs} ${STATIC_FILES}
	WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)


# Distro package name only. project(), the alligator binary, and
# alligator.service stay named alligator.
set(CPACK_PACKAGE_NAME "alligatormon")
set(CPACK_PACKAGE_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
set(CPACK_FREEBSD_PACKAGE_LICENSE "APACHE20")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "amoshi.mandrakeuser@gmail.com")
set(CPACK_PACKAGE_CONTACT "amoshi.mandrakeuser@gmail.com")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/alligatormon/alligator")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "alligator is aggregator for system and software metrics")
set(CPACK_RPM_PACKAGE_DESCRIPTION "alligator is aggregator for system and software metrics")
set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "${CPACK_RPM_PACKAGE_DESCRIPTION}")
# Take over hosts that already have the previous package name installed.
set(CPACK_RPM_PACKAGE_OBSOLETES "alligator")
set(CPACK_RPM_PACKAGE_PROVIDES "alligator")
set(CPACK_DEBIAN_PACKAGE_REPLACES "alligator")
set(CPACK_DEBIAN_PACKAGE_CONFLICTS "alligator")
set(CPACK_DEBIAN_PACKAGE_PROVIDES "alligator")

IF(${CMAKE_SYSTEM_NAME} MATCHES "FreeBSD")
	# Absolute destinations: default CMAKE_INSTALL_PREFIX is /usr/local, so
	# relative "usr/local/bin" / "var/lib/..." became /usr/local/usr/local/bin
	# and /usr/local/var/lib/alligator. Match FreeBSD LOCALBASE + FHS var.
	install(TARGETS ${HEAD} RUNTIME DESTINATION /usr/local/bin)
	install(FILES grok-patterns/patterns.conf DESTINATION /usr/local/etc/grok-patterns)
	install(FILES "${CMAKE_SOURCE_DIR}/puppeteer/puppeteer-alligator.js"
		DESTINATION /var/lib/alligator)
	if(EXISTS "/var/lib/alligator/parseJks.so")
		install(FILES "/var/lib/alligator/parseJks.so" DESTINATION /var/lib/alligator)
	endif()
	install(DIRECTORY DESTINATION /var/lib/alligator/)
	set(CPACK_GENERATOR "FREEBSD")
	set(CPACK_SET_DESTDIR ON)
	set(CPACK_PACKAGING_INSTALL_PREFIX "/")
	set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${PROJECT_VERSION}-FreeBSD")
	set(CPACK_FREEBSD_PACKAGE_MAINTAINER "${CPACK_PACKAGE_CONTACT}")
	set(CPACK_FREEBSD_PACKAGE_ORIGIN "misc/${CPACK_PACKAGE_NAME}")
	set(CPACK_FREEBSD_PACKAGE_COMMENT "${CPACK_PACKAGE_DESCRIPTION_SUMMARY}")
	set(CPACK_FREEBSD_PACKAGE_DESCRIPTION "${CPACK_RPM_PACKAGE_DESCRIPTION}")
	set(CPACK_FREEBSD_PACKAGE_WWW "${CPACK_PACKAGE_HOMEPAGE_URL}")
ENDIF(${CMAKE_SYSTEM_NAME} MATCHES "FreeBSD")
IF(${CMAKE_SYSTEM_NAME} MATCHES "Linux")
	install(FILES grok-patterns/patterns.conf DESTINATION /etc/grok-patterns)
	if(ALLIGATOR_SYSTEM_DEPS)
		install(TARGETS ${HEAD} RUNTIME DESTINATION /usr/bin)
		install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/puppeteer/puppeteer-alligator.js"
			DESTINATION /usr/share/alligator)
	else()
		install(FILES alligator.service DESTINATION /usr/lib/systemd/system)
		install(FILES /var/lib/alligator/parseJks.so DESTINATION /var/lib/alligator)
		install(FILES /var/lib/alligator/puppeteer-alligator.js DESTINATION /var/lib/alligator)
		install(FILES build/alligator
			PERMISSIONS OWNER_EXECUTE OWNER_WRITE OWNER_READ
			DESTINATION /usr/bin)
	endif()
	set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${PROJECT_VERSION}-Linux")
ENDIF(${CMAKE_SYSTEM_NAME} MATCHES "Linux")

IF(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
	# Relative destinations only: productbuild does not remap absolute
	# DESTINATION (same as Bundle). Prefix "/" so the pkg still contains
	# /usr/local/bin/alligator. /usr/bin is SIP-protected.
	install(TARGETS ${HEAD} RUNTIME DESTINATION usr/local/bin)
	install(FILES grok-patterns/patterns.conf DESTINATION usr/local/etc/grok-patterns)
	install(FILES "${CMAKE_SOURCE_DIR}/puppeteer/puppeteer-alligator.js"
		DESTINATION var/lib/alligator)
	set(CPACK_GENERATOR "productbuild")
	set(CPACK_SET_DESTDIR ON)
	set(CPACK_PACKAGING_INSTALL_PREFIX "/")
	set(CPACK_PACKAGE_FILE_NAME "${CPACK_PACKAGE_NAME}-${PROJECT_VERSION}-macOS")
	set(CPACK_PRODUCTBUILD_IDENTIFIER "io.alligator.metrics")
ENDIF()

# Empty /var/lib/alligator dir for Linux packages (RPM/DEB + DESTDIR).
# Darwin productbuild already creates it by installing puppeteer-alligator.js.
IF(${CMAKE_SYSTEM_NAME} MATCHES "Linux")
	install(DIRECTORY DESTINATION /var/lib/alligator/)
ENDIF()

set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION	/usr/bin
							/usr/lib/systemd
							/usr/lib/systemd/system)

# productbuild only accepts .txt/.rtf/.html licenses (not extensionless LICENSE).
configure_file(
	"${PROJECT_SOURCE_DIR}/../LICENSE"
	"${CMAKE_BINARY_DIR}/LICENSE.txt"
	COPYONLY
)
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_BINARY_DIR}/LICENSE.txt")
set(CPACK_RPM_PACKAGE_LICENSE "Apache-2.0")
include(CPack)

