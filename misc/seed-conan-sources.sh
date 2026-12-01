#!/bin/sh
# Seed Conan's source download cache with tarballs that some CI addresses
# cannot fetch from the original URLs:
#   - sourceware.org returns 403 for elfutils/0.195;
#   - github.com serves a hash-mismatched flex/2.6.4 release asset to some
#     proxies (the Conan recipe then aborts with "sha256 hash failed").
# The sha256 values below are the ones from the Conan Center recipes. When the
# cache file exists, Conan skips the download and uses it directly.
set -eu

conan_home="${CONAN_HOME:-$HOME/.conan2}"
cache="$conan_home/sources"
mkdir -p "$cache/s" "$cache/locks"

fetch() {
	sha=$1
	url=$2
	dest="$cache/s/$sha"
	if [ -f "$dest" ]; then
		return 0
	fi
	if command -v curl >/dev/null 2>&1; then
		curl -fsSL -o "$dest" "$url"
	elif command -v wget >/dev/null 2>&1; then
		wget -q -O "$dest" "$url"
	else
		echo "seed-conan-sources: neither curl nor wget is available" >&2
		return 1
	fi
	echo "$sha  $dest" | sha256sum -c - >/dev/null
}

fetch 37629fdf7f1f3dc2818e138fca2b8094177d6c2d0f701d3bb650a561218dc026 \
	https://mirrors.kernel.org/sourceware/elfutils/0.195/elfutils-0.195.tar.bz2
fetch e87aae032bf07c26f85ac0ed3250998c37621d95f8bd748b31f15b33c45ee995 \
	https://deb.debian.org/debian/pool/main/f/flex/flex_2.6.4.orig.tar.gz

if ! grep -q '^core.sources:download_cache=' "$conan_home/global.conf" 2>/dev/null; then
	echo "core.sources:download_cache=$cache" >> "$conan_home/global.conf"
fi
