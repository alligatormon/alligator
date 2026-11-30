#!/bin/sh
# Distro bpftool is often older than the kernel of a CI runner. Ubuntu 22.04's
# 5.15 bpftool rejects /sys/kernel/btf/vmlinux with EINVAL (-22). Build a
# current bpftool when the one on PATH cannot dump that file.
set -eu

if command -v bpftool >/dev/null 2>&1 \
	&& bpftool btf dump file /sys/kernel/btf/vmlinux format raw >/dev/null 2>&1
then
	exit 0
fi

echo "install-bpftool: building bpftool v7.5.0"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
git clone --recurse-submodules --shallow-submodules --depth 1 --branch v7.5.0 \
	https://github.com/libbpf/bpftool.git "$tmp/bpftool"
make -C "$tmp/bpftool/src" -j"$(nproc)"
install -m 0755 "$tmp/bpftool/src/bpftool" /usr/local/bin/bpftool
bpftool version
