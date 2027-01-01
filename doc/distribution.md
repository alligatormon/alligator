# Distribution

## Docker
```
docker run -v /app/alligator.conf:/etc/alligator.conf alligatormon/alligator
```

Packages are published as `alligatormon` (RPM, DEB, FreeBSD pkg, macOS pkg). The installed program is still `alligator`, and on Linux the unit is still `alligator.service`.

## Centos 7, Centos 9
```
[rpm_alligator]
name=rpm_alligator
baseurl=https://packagecloud.io/amoshi/alligator/el/$releasever/$basearch
repo_gpgcheck=1
gpgcheck=0
enabled=1
gpgkey=https://packagecloud.io/amoshi/alligator/gpgkey
sslverify=1
sslcacert=/etc/pki/tls/certs/ca-bundle.crt
metadata_expire=300

```

## Ubuntu
Install prerequisites and import the Packagecloud GPG key. On Debian/Ubuntu 22.04+, prefer `signed-by` instead of deprecated `apt-key`:

```
apt install -y curl gnupg apt-transport-https
curl -fsSL https://packagecloud.io/amoshi/alligator/gpgkey | gpg --dearmor -o /usr/share/keyrings/alligator-packagecloud.gpg
```

### Ubuntu 20.04:
```
echo 'deb [signed-by=/usr/share/keyrings/alligator-packagecloud.gpg] https://packagecloud.io/amoshi/alligator/ubuntu/ focal main' | tee /etc/apt/sources.list.d/alligator.list
```

### Ubuntu 22.04:
```
echo 'deb [signed-by=/usr/share/keyrings/alligator-packagecloud.gpg] https://packagecloud.io/amoshi/alligator/ubuntu/ jammy main' | tee /etc/apt/sources.list.d/alligator.list
```

### Ubuntu 24.04:
```
echo 'deb [signed-by=/usr/share/keyrings/alligator-packagecloud.gpg] https://packagecloud.io/amoshi/alligator/ubuntu/ noble main' | tee /etc/apt/sources.list.d/alligator.list
```

### Ubuntu 26.04:
```
echo 'deb [signed-by=/usr/share/keyrings/alligator-packagecloud.gpg] https://packagecloud.io/amoshi/alligator/ubuntu/ resolute main' | tee /etc/apt/sources.list.d/alligator.list
```

## Debian
### Debian 11
```
echo 'deb [signed-by=/usr/share/keyrings/alligator-packagecloud.gpg] https://packagecloud.io/amoshi/alligator/ubuntu bullseye main' | tee /etc/apt/sources.list.d/alligator.list
```

### Debian 12
```
echo 'deb [signed-by=/usr/share/keyrings/alligator-packagecloud.gpg] https://packagecloud.io/amoshi/alligator/ubuntu bookworm main' | tee /etc/apt/sources.list.d/alligator.list
```

## macOS
Apple Silicon (arm64) CLI package. Download `alligatormon-<version>-macOS.pkg` from [GitHub Releases](https://github.com/alligatormon/alligator/releases). It is not published to Packagecloud. `/usr/bin` is SIP-protected; the installer puts the binary in `/usr/local/bin`.

```
xattr -cr alligatormon-*-macOS.pkg
sudo installer -pkg alligatormon-*-macOS.pkg -target /
alligator --version
```

Or copy the signed `alligator-macos-arm64` artifact:

```
sudo install -m 755 alligator-macos-arm64 /usr/local/bin/alligator
xattr -cr /usr/local/bin/alligator
```

The build is ad-hoc signed, not Apple-notarized. Finder “Open” on a `.app` (or a quarantined download) shows *Apple could not verify … malware*. Install from Terminal as above, or allow the pkg under **System Settings → Privacy & Security**. Notarization needs a paid Apple Developer ID.

CI: [`.github/workflows/macos.yml`](../.github/workflows/macos.yml) on GitHub-hosted `macos-15` runners, on version tags (`*.*.*`). The `.pkg` is a workflow artifact and is attached to the [GitHub Release](https://github.com/alligatormon/alligator/releases).

## FreeBSD
Download `alligatormon-<version>-FreeBSD.pkg` from [GitHub Releases](https://github.com/alligatormon/alligator/releases) and install:

```
pkg add alligatormon-<version>-FreeBSD.pkg
```

There is no official FreeBSD ports/pkg repository entry yet. You can also build from source (see **Build** below).

CI: [`.github/workflows/freebsd.yml`](../.github/workflows/freebsd.yml) runs a FreeBSD 14 VM on a GitHub-hosted Ubuntu runner, on version tags (`*.*.*`). The `.pkg` is a workflow artifact and is attached to the GitHub Release. A self-managed VirtualBox GitLab runner is optional — see [ci-freebsd-virtualbox.md](ci-freebsd-virtualbox.md).

## OpenWrt
OpenWrt 25.12 `.apk` packages are published on [GitHub Releases](https://github.com/alligatormon/alligator/releases). The package name is `alligatormon`; the installed program is `/usr/bin/alligator`.

- OpenWrt One and other **mediatek/filogic** boards: `alligatormon-<version>-openwrt-25.12-aarch64_cortex-a53.apk`
- **x86_64** (`x86/64`): `alligatormon-<version>-openwrt-25.12-x86_64.apk`

Install the file that matches the device architecture. An `x86_64` package does not install on OpenWrt One.

```
apk add --allow-untrusted ./alligatormon-<version>-openwrt-25.12-aarch64_cortex-a53.apk
/etc/init.d/alligator enable
/etc/init.d/alligator start
wget -qO- http://192.168.1.1:1111/metrics | grep alligator_version
```

The default config listens on `192.168.1.1:1111` (OpenWrt LAN) and enables the `base`, `disk`, `wifi`, `network`, and `smart` collectors. To scrape from another address, edit `tcp` in `/etc/alligator.conf` and restart the service. `reload` restarts Alligator.

This OpenWrt build links `libpcre2` and leaves PostgreSQL, Kafka, systemd, libvirt, and eBPF collectors disabled.

CI: [`.github/workflows/openwrt.yml`](../.github/workflows/openwrt.yml) builds both packages in the OpenWrt 25.12 SDK on every push to `master` and on version tags (`*.*.*`). The `.apk` files are workflow artifacts; tag builds also attach them to the GitHub Release.

# Build
CMake is used as build system. Dependencies are supplied with conan and git submodules.
To build use these commands:
## Dependency installation:
```
git submodule sync --recursive
git submodule update --init --recursive
cd src
conan install . --build=missing -s build_type=Debug
conan build external/
```

For CentOS 7, use the pinned deps first:
```
cp ../misc/centos7/conanfile.py ./conanfile.py
conan install . --build=missing -s build_type=Debug
```

## Build alligator
```
cmake -S . -B build \
  -DCMAKE_TOOLCHAIN_FILE=build/Debug/generators/conan_toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
```

Do not pass `--output-folder=build` to `conan install` when using `cmake_layout`: that nests
generators under `build/build/<Config>/generators` and breaks the paths above.
