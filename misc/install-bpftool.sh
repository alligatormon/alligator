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
# bpftool strips its BPF objects with llvm-strip. Some distributions install
# only the versioned binary (llvm-strip-14) or the clang package without llvm.
llvm_strip=$(command -v llvm-strip || true)
if [ -z "$llvm_strip" ]; then
	for candidate in llvm-strip-19 llvm-strip-18 llvm-strip-17 llvm-strip-16 \
		llvm-strip-15 llvm-strip-14 llvm-strip-13; do
		if command -v "$candidate" >/dev/null 2>&1; then
			llvm_strip=$candidate
			break
		fi
	done
fi
if [ -z "$llvm_strip" ]; then
	echo "install-bpftool: llvm-strip not found, falling back to strip" >&2
	llvm_strip=strip
fi
make -C "$tmp/bpftool/src" -j"$(nproc)" LLVM_STRIP="$llvm_strip"
install -m 0755 "$tmp/bpftool/src/bpftool" /usr/local/bin/bpftool
bpftool version
