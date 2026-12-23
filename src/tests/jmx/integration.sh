#!/bin/bash
# HotSpot JMX integration checks for Alligator. Not part of alligator_tests.
set -u
ROOT=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
ALLI=${ALLI:-$ROOT/build-macos/alligator}
WORK=${WORK:-/tmp/jmxwire/it}
JAVA21=${JAVA21:-/Library/Java/JavaVirtualMachines/jdk-21.jdk/Contents/Home/bin/java}
JAVAC21=${JAVAC21:-/Library/Java/JavaVirtualMachines/jdk-21.jdk/Contents/Home/bin/javac}
JAVA8=${JAVA8:-/Library/Internet Plug-Ins/JavaAppletPlugin.plugin/Contents/Home/bin/java}
PASS=0
FAIL=0
PIDS=()

cleanup() {
  local p
  for p in "${PIDS[@]:-}"; do
    kill "$p" 2>/dev/null || true
  done
  sleep 0.2
  for p in "${PIDS[@]:-}"; do
    kill -9 "$p" 2>/dev/null || true
  done
}
trap cleanup EXIT

note() { printf '%s\n' "$*"; }
ok() { PASS=$((PASS+1)); note "PASS $*"; }
bad() { FAIL=$((FAIL+1)); note "FAIL $*"; }

wait_metric() {
  local port=$1 expr=$2
  local i
  for i in $(seq 1 24); do
    if curl -fsS --max-time 1 "http://127.0.0.1:${port}/metrics" >"$WORK/metrics.$port" 2>/dev/null; then
      if grep -Eq "$expr" "$WORK/metrics.$port"; then
        return 0
      fi
    fi
    sleep 0.5
  done
  return 1
}

start_alligator() {
  local conf=$1 log=$2
  "$ALLI" "$conf" >"$log" 2>&1 &
  PIDS+=($!)
}

if [ ! -x "$ALLI" ]; then
  note "missing alligator binary: $ALLI"
  exit 1
fi

rm -rf "$WORK"
mkdir -p "$WORK/tls"
cd "$WORK/tls"
openssl req -x509 -newkey rsa:2048 -keyout ca.key -out ca.pem -days 2 -nodes -subj /CN=jmx-ca >/dev/null 2>&1
openssl req -newkey rsa:2048 -keyout server.key -out server.csr -nodes -subj /CN=localhost >/dev/null 2>&1
openssl x509 -req -in server.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out server.pem -days 2 \
  -extfile <(printf 'subjectAltName=DNS:localhost,IP:127.0.0.1\n') >/dev/null 2>&1
openssl req -newkey rsa:2048 -keyout client.key -out client.csr -nodes -subj /CN=alligator-client >/dev/null 2>&1
openssl x509 -req -in client.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out client.pem -days 2 >/dev/null 2>&1
openssl req -x509 -newkey rsa:2048 -keyout other.key -out other.pem -days 2 -nodes -subj /CN=other-ca >/dev/null 2>&1
openssl req -newkey rsa:2048 -keyout expired.key -out expired.csr -nodes -subj /CN=localhost >/dev/null 2>&1
openssl x509 -req -in expired.csr -CA ca.pem -CAkey ca.key -CAcreateserial -out expired.pem \
  -not_before 20200101000000Z -not_after 20200102000000Z \
  -extfile <(printf 'subjectAltName=DNS:localhost,IP:127.0.0.1\n') >/dev/null 2>&1
openssl pkcs12 -export -in server.pem -inkey server.key -out server.p12 -name jmx -passout pass:changeit >/dev/null 2>&1
keytool -importkeystore -destkeystore server.jks -srckeystore server.p12 -srcstoretype pkcs12 \
  -srcstorepass changeit -deststorepass changeit -noprompt >/dev/null
keytool -importcert -alias ca -file ca.pem -keystore trust.jks -storepass changeit -noprompt >/dev/null
keytool -importcert -alias client -file client.pem -keystore trust.jks -storepass changeit -noprompt >/dev/null
openssl pkcs12 -export -in expired.pem -inkey expired.key -out expired.p12 -name jmx -passout pass:changeit >/dev/null 2>&1
keytool -importkeystore -destkeystore expired.jks -srckeystore expired.p12 -srcstoretype pkcs12 \
  -srcstorepass changeit -deststorepass changeit -noprompt >/dev/null

printf 'monitorRole secret\n' > "$WORK/jmx.password"
chmod 600 "$WORK/jmx.password"
printf 'monitorRole readonly\ncontrolRole readwrite\n' > "$WORK/jmx.access"

start_jvm() {
  local java=$1 port=$2
  shift 2
  "$java" "$@" -cp "$WORK" SleepJvm >"$WORK/jvm.$port.log" 2>&1 &
  PIDS+=($!)
}

cat > "$WORK/SleepJvm.java" <<'EOF'
public class SleepJvm {
    public static void main(String[] args) throws Exception {
        // LastGcInfo stays null until a collection has happened.
        System.gc();
        Thread.sleep(Long.MAX_VALUE);
    }
}
EOF
"$JAVAC21" --release 8 "$WORK/SleepJvm.java"

start_jvm "$JAVA21" 19301 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19301 \
  -Dcom.sun.management.jmxremote.authenticate=false -Dcom.sun.management.jmxremote.ssl=false \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1

start_jvm "$JAVA21" 19302 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19302 \
  -Dcom.sun.management.jmxremote.authenticate=true -Dcom.sun.management.jmxremote.ssl=false \
  -Dcom.sun.management.jmxremote.password.file="$WORK/jmx.password" \
  -Dcom.sun.management.jmxremote.access.file="$WORK/jmx.access" \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1

start_jvm "$JAVA21" 19303 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19303 \
  -Dcom.sun.management.jmxremote.authenticate=false -Dcom.sun.management.jmxremote.ssl=true \
  -Dcom.sun.management.jmxremote.registry.ssl=false \
  -Djavax.net.ssl.keyStore="$WORK/tls/server.jks" -Djavax.net.ssl.keyStorePassword=changeit \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1

start_jvm "$JAVA21" 19304 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19304 \
  -Dcom.sun.management.jmxremote.authenticate=true -Dcom.sun.management.jmxremote.ssl=true \
  -Dcom.sun.management.jmxremote.registry.ssl=false \
  -Dcom.sun.management.jmxremote.password.file="$WORK/jmx.password" \
  -Dcom.sun.management.jmxremote.access.file="$WORK/jmx.access" \
  -Djavax.net.ssl.keyStore="$WORK/tls/server.jks" -Djavax.net.ssl.keyStorePassword=changeit \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1

start_jvm "$JAVA21" 19305 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19305 \
  -Dcom.sun.management.jmxremote.authenticate=false -Dcom.sun.management.jmxremote.ssl=true \
  -Dcom.sun.management.jmxremote.registry.ssl=false \
  -Dcom.sun.management.jmxremote.ssl.need.client.auth=true \
  -Djavax.net.ssl.keyStore="$WORK/tls/server.jks" -Djavax.net.ssl.keyStorePassword=changeit \
  -Djavax.net.ssl.trustStore="$WORK/tls/trust.jks" -Djavax.net.ssl.trustStorePassword=changeit \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1

start_jvm "$JAVA21" 19306 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19306 \
  -Dcom.sun.management.jmxremote.authenticate=false -Dcom.sun.management.jmxremote.ssl=true \
  -Dcom.sun.management.jmxremote.registry.ssl=true \
  -Djavax.net.ssl.keyStore="$WORK/tls/server.jks" -Djavax.net.ssl.keyStorePassword=changeit \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1

start_jvm "$JAVA21" 19307 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19307 \
  -Dcom.sun.management.jmxremote.authenticate=false -Dcom.sun.management.jmxremote.ssl=true \
  -Dcom.sun.management.jmxremote.registry.ssl=false \
  -Djavax.net.ssl.keyStore="$WORK/tls/expired.jks" -Djavax.net.ssl.keyStorePassword=changeit \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1

start_jvm "$JAVA21" 19310 \
  -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19310 \
  -Dcom.sun.management.jmxremote.authenticate=false -Dcom.sun.management.jmxremote.ssl=false \
  -Dcom.sun.management.jmxremote.registry.ssl=true \
  -Djavax.net.ssl.keyStore="$WORK/tls/server.jks" -Djavax.net.ssl.keyStorePassword=changeit \
  -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=localhost

JAVA8_OK=0
if "$JAVA8" -version >/dev/null 2>&1; then
  start_jvm "$JAVA8" 19308 \
    -Dcom.sun.management.jmxremote -Dcom.sun.management.jmxremote.port=19308 \
    -Dcom.sun.management.jmxremote.authenticate=false -Dcom.sun.management.jmxremote.ssl=false \
    -Dcom.sun.management.jmxremote.local.only=false -Djava.rmi.server.hostname=127.0.0.1
  JAVA8_OK=1
fi

sleep 3

write_conf() {
  local file=$1 port=$2 url=$3
  shift 3
  cat > "$file" <<EOF
log_level debug;
entrypoint {
    tcp ${port};
    handler prometheus;
}
aggregate {
    jmx ${url} $*
    timeout=4000;
}
EOF
}

write_conf "$WORK/plain.conf" 19401 "jmx://127.0.0.1:19301/jmxrmi?object=java.lang:type=Memory"
write_conf "$WORK/auth.conf" 19402 "jmx://127.0.0.1:19302/jmxrmi?object=java.lang:type=Memory" \
  "username=monitorRole password=secret"
write_conf "$WORK/badauth.conf" 19403 "jmx://127.0.0.1:19302/jmxrmi?object=java.lang:type=Memory" \
  "username=monitorRole password=wrong-secret"
write_conf "$WORK/conn-tls.conf" 19404 "jmx://127.0.0.1:19303/jmxrmi?object=java.lang:type=Memory" \
  "jmx_registry_tls=off tls_ca=$WORK/tls/ca.pem tls_server_name=localhost"
write_conf "$WORK/conn-tls-auth.conf" 19405 "jmx://127.0.0.1:19304/jmxrmi?object=java.lang:type=Memory" \
  "username=monitorRole password=secret tls_ca=$WORK/tls/ca.pem tls_server_name=localhost"
write_conf "$WORK/mtls.conf" 19406 "jmx://127.0.0.1:19305/jmxrmi?object=java.lang:type=Memory" \
  "tls_ca=$WORK/tls/ca.pem tls_certificate=$WORK/tls/client.pem tls_key=$WORK/tls/client.key tls_server_name=localhost"
write_conf "$WORK/reg-tls.conf" 19407 "tls://127.0.0.1:19306/jmxrmi?object=java.lang:type=Memory" \
  "jmx_registry_tls=on tls_ca=$WORK/tls/ca.pem tls_server_name=localhost"
write_conf "$WORK/reg-tls-plain.conf" 19415 "tls://127.0.0.1:19310/jmxrmi?object=java.lang:type=Memory" \
  "jmx_registry_tls=on jmx_connector_tls=off tls_ca=$WORK/tls/ca.pem tls_server_name=localhost"
write_conf "$WORK/badca.conf" 19408 "jmx://127.0.0.1:19303/jmxrmi?object=java.lang:type=Memory" \
  "tls_ca=$WORK/tls/other.pem tls_server_name=localhost"
write_conf "$WORK/badhost.conf" 19409 "jmx://127.0.0.1:19303/jmxrmi?object=java.lang:type=Memory" \
  "tls_ca=$WORK/tls/ca.pem tls_server_name=wrong.example"
write_conf "$WORK/expired.conf" 19410 "jmx://127.0.0.1:19307/jmxrmi?object=java.lang:type=Memory" \
  "tls_ca=$WORK/tls/ca.pem tls_server_name=localhost"
write_conf "$WORK/filter.conf" 19411 "jmx://127.0.0.1:19301/jmxrmi" \
  "jmx_include_object_name='java.lang:type=Memory' jmx_exclude_attribute=Verbose"
write_conf "$WORK/map.conf" 19412 "jmx://127.0.0.1:19301/jmxrmi?object=java.lang:type=Memory" \
  "jmx_rules='[{\"pattern\":\"java.lang<type=Memory><used>HeapMemoryUsage: (.*)\",\"name\":\"jvm_memory_heap_used\",\"type\":\"gauge\",\"help\":\"heap\"}]'"
write_conf "$WORK/all.conf" 19416 "jmx://127.0.0.1:19301/jmxrmi"
write_conf "$WORK/exporter.conf" 19417 "jmx://127.0.0.1:19301/jmxrmi" \
  "jmx_exporter_names=on jmx_lowercase_output_name=on"
if [ "$JAVA8_OK" -eq 1 ]; then
  write_conf "$WORK/java8.conf" 19413 "jmx://127.0.0.1:19308/jmxrmi?object=java.lang:type=Memory"
fi

start_alligator "$WORK/plain.conf" "$WORK/plain.log"
start_alligator "$WORK/auth.conf" "$WORK/auth.log"
start_alligator "$WORK/badauth.conf" "$WORK/badauth.log"
start_alligator "$WORK/conn-tls.conf" "$WORK/conn-tls.log"
start_alligator "$WORK/conn-tls-auth.conf" "$WORK/conn-tls-auth.log"
start_alligator "$WORK/mtls.conf" "$WORK/mtls.log"
start_alligator "$WORK/reg-tls.conf" "$WORK/reg-tls.log"
start_alligator "$WORK/reg-tls-plain.conf" "$WORK/reg-tls-plain.log"
start_alligator "$WORK/badca.conf" "$WORK/badca.log"
start_alligator "$WORK/badhost.conf" "$WORK/badhost.log"
start_alligator "$WORK/expired.conf" "$WORK/expired.log"
start_alligator "$WORK/filter.conf" "$WORK/filter.log"
start_alligator "$WORK/map.conf" "$WORK/map.log"
start_alligator "$WORK/all.conf" "$WORK/all.log"
start_alligator "$WORK/exporter.conf" "$WORK/exporter.log"
if [ -f "$WORK/java8.conf" ]; then
  start_alligator "$WORK/java8.conf" "$WORK/java8.log"
fi

python3 - <<'PY' &
import socket
s = socket.socket()
s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
s.bind(("127.0.0.1", 19309))
s.listen(8)
while True:
    c, _ = s.accept()
    c.close()
PY
PIDS+=($!)
write_conf "$WORK/interrupt.conf" 19414 "tls://127.0.0.1:19309/jmxrmi" \
  "tls_ca=$WORK/tls/ca.pem tls_server_name=localhost"
start_alligator "$WORK/interrupt.conf" "$WORK/interrupt.log"

check_up() {
  local name=$1 port=$2
  if wait_metric "$port" '^jmx_up 1$'; then ok "$name"; else bad "$name"; tail -20 "$WORK/$name.log" || true; fi
}
check_down() {
  local name=$1 port=$2 needle=$3
  if wait_metric "$port" '^jmx_up 0$'; then
    if grep -q "$needle" "$WORK/$name.log"; then ok "$name"; else bad "$name missing log $needle"; tail -30 "$WORK/$name.log"; fi
  else
    bad "$name did not report jmx_up 0"
    tail -20 "$WORK/$name.log" || true
  fi
  if grep -q 'wrong-secret\|password=secret' "$WORK/$name.log"; then
    bad "$name logged a credential"
  fi
}

check_up plain 19401
check_up auth 19402
check_down badauth 19403 "authentication failed"
check_up conn-tls 19404
check_up conn-tls-auth 19405
check_up mtls 19406
check_up reg-tls 19407
check_up reg-tls-plain 19415
check_down badca 19408 "unable to get local issuer certificate"
check_down badhost 19409 "hostname mismatch"
check_down expired 19410 "certificate has expired"
check_down interrupt 19414 "jmx TLS handshake failed"
if [ -f "$WORK/java8.conf" ]; then
  if ! grep -q 'jmx ready\|Listening\|Management' "$WORK/jvm.19308.log" 2>/dev/null; then
    :
  fi
  check_up java8 19413
  if [ "$FAIL" -gt 0 ] && grep -q 'UnsupportedClassVersionError\|connection refused' "$WORK/java8.log" "$WORK/jvm.19308.log" 2>/dev/null; then
    note "java8 detail:"
    tail -5 "$WORK/jvm.19308.log" || true
  fi
fi

if wait_metric 19411 '^jmx_up 1$'; then
  if grep -q 'attribute="Verbose"' "$WORK/metrics.19411"; then bad filter-verbose
  elif grep -q 'type="Threading"' "$WORK/metrics.19411"; then bad filter-threading
  elif ! grep -q 'type="Memory"' "$WORK/metrics.19411"; then bad filter-memory
  else ok filter
  fi
else
  bad filter
  tail -20 "$WORK/filter.log"
fi

if wait_metric 19412 '^jvm_memory_heap_used'; then ok mapping; else bad mapping; tail -20 "$WORK/map.log"; fi

if wait_metric 19417 '^jmx_up 1$'; then
  curl -fsS --max-time 2 "http://127.0.0.1:19417/metrics" >"$WORK/metrics.19417" || true
  if ! grep -q '^java_lang_memory_heapmemoryusage_used ' "$WORK/metrics.19417"; then
    bad exporter-heap
  elif ! grep -q '^java_lang_runtime_uptime ' "$WORK/metrics.19417"; then
    bad exporter-runtime
  elif ! grep -q '^java_lang_codecachemanager_valid{type="MemoryManager"} ' "$WORK/metrics.19417"; then
    bad exporter-manager
  elif ! grep -Eq '^java_lang_g1_old_generation_lastgcinfo_memoryusageaftergc_committed\{.*key="G1 Old Gen"' "$WORK/metrics.19417"; then
    bad exporter-tabular
  elif grep -q '^jmx_value' "$WORK/metrics.19417"; then
    bad exporter-still-jmx-value
  else
    ok exporter-names
  fi
  if [ "$FAIL" -gt 0 ]; then
    grep -E '^java_lang_|^jmx_' "$WORK/metrics.19417" | head -40 || true
    tail -20 "$WORK/exporter.log"
  fi
else
  bad exporter-names
  tail -20 "$WORK/exporter.log"
fi

# Runtime.getBootClassPath throws on modern HotSpot. The scrape must consume that
# exception and continue, otherwise later MBeans disappear and jmx_up stays 1.
if wait_metric 19416 '^jmx_up 1$'; then
  if grep -q 'type="Threading"' "$WORK/metrics.19416" && grep -q 'type="OperatingSystem"' "$WORK/metrics.19416"; then
    ok unfiltered-continues-after-exception
  else
    bad unfiltered-continues-after-exception
    grep -E '^jmx_(up|mbeans|samples)' "$WORK/metrics.19416" || true
    tail -20 "$WORK/all.log"
  fi
else
  bad unfiltered-continues-after-exception
  tail -20 "$WORK/all.log"
fi

if grep -q 'wrong-secret' "$WORK/badauth.log"; then
  bad badauth-secret-log
fi

note "integration passed=$PASS failed=$FAIL"
[ "$FAIL" -eq 0 ]
