**Language / Язык:** [English](../distribution.md) | [Русский](distribution.md)

# Дистрибуция

## Docker
```
docker run -v /app/alligator.conf:/etc/alligator.conf alligatormon/alligator
```

Пакеты публикуются как `alligatormon` (RPM, DEB, pkg FreeBSD, pkg macOS). Установленная программа по-прежнему `alligator`, на Linux юнит по-прежнему `alligator.service`.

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
Установите зависимости и импортируйте GPG-ключ Packagecloud. На Debian/Ubuntu 22.04+ предпочтительнее `signed-by` вместо устаревшего `apt-key`:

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
CLI-пакет для Apple Silicon (arm64). Скачайте `alligatormon-<version>-macOS.pkg` с [GitHub Releases](https://github.com/alligatormon/alligator/releases). В Packagecloud не публикуется. `/usr/bin` закрыт SIP; установщик кладёт бинарник в `/usr/local/bin`.

```
xattr -cr alligatormon-*-macOS.pkg
sudo installer -pkg alligatormon-*-macOS.pkg -target /
alligator --version
```

Или скопируйте подписанный артефакт `alligator-macos-arm64`:

```
sudo install -m 755 alligator-macos-arm64 /usr/local/bin/alligator
xattr -cr /usr/local/bin/alligator
```

Сборка подписана ad-hoc, без нотаризации Apple. «Open» в Finder для `.app` (и карантин у скачанного файла) даёт *Apple could not verify … malware*. Ставьте из Terminal, как выше, либо разрешите pkg в **System Settings → Privacy & Security**. Нотаризация требует платного Apple Developer ID.

CI: [`.github/workflows/macos.yml`](../../.github/workflows/macos.yml) на GitHub-hosted раннерах `macos-15`, по тегам версии (`*.*.*`). `.pkg` сохраняется как artifact workflow и прикрепляется к [GitHub Release](https://github.com/alligatormon/alligator/releases).

## FreeBSD
Скачайте `alligatormon-<version>-FreeBSD.pkg` с [GitHub Releases](https://github.com/alligatormon/alligator/releases) и установите:

```
pkg add alligatormon-<version>-FreeBSD.pkg
```

Официальной записи в ports/pkg пока нет. Можно собрать из исходников (см. **Сборка** ниже).

CI: [`.github/workflows/freebsd.yml`](../../.github/workflows/freebsd.yml) запускает VM FreeBSD 14 на GitHub-hosted Ubuntu по тегам версии (`*.*.*`). `.pkg` — artifact workflow и вложение GitHub Release. Self-managed GitLab runner с VirtualBox опционален — см. [ci-freebsd-virtualbox.md](../ci-freebsd-virtualbox.md).

## OpenWrt
Пакеты `.apk` для OpenWrt 25.12 публикуются в [GitHub Releases](https://github.com/alligatormon/alligator/releases). Имя пакета — `alligatormon`, установленная программа — `/usr/bin/alligator`.

- OpenWrt One и другие платы **mediatek/filogic**: `alligatormon-<version>-openwrt-25.12-aarch64_cortex-a53.apk`
- **x86_64** (`x86/64`): `alligatormon-<version>-openwrt-25.12-x86_64.apk`

Ставьте файл под архитектуру устройства. Пакет `x86_64` на OpenWrt One не установится.

```
apk add --allow-untrusted ./alligatormon-<version>-openwrt-25.12-aarch64_cortex-a53.apk
/etc/init.d/alligator enable
/etc/init.d/alligator start
wget -qO- http://192.168.1.1:1111/metrics | grep alligator_version
```

Конфиг по умолчанию слушает `192.168.1.1:1111` (LAN OpenWrt) и включает collectors `base`, `disk`, `wifi`, `network` и `smart`. Чтобы scrape шёл с другого адреса, измените `tcp` в `/etc/alligator.conf` и перезапустите сервис. `reload` перезапускает Alligator.

Эта сборка OpenWrt линкуется с `libpcre2`; collectors PostgreSQL, Kafka, systemd, libvirt и eBPF выключены.

CI: [`.github/workflows/openwrt.yml`](../../.github/workflows/openwrt.yml) собирает оба пакета в SDK OpenWrt 25.12 при каждом push в `master` и по тегам версии (`*.*.*`). `.apk` сохраняются как artifact workflow; сборка по тегу также прикрепляет их к GitHub Release.

# Сборка
В качестве системы сборки используется CMake. Зависимости поставляются через conan и git submodules.
Для сборки выполните следующие команды:
## Установка зависимостей:
```
git submodule sync --recursive
git submodule update --init --recursive
cd src
conan install . --build=missing -s build_type=Debug
conan build external/
```

Для CentOS 7 сначала используйте закреплённые зависимости:
```
cp ../misc/centos7/conanfile.py ./conanfile.py
conan install . --build=missing -s build_type=Debug
```

## Сборка alligator
```
cmake -S . -B build \
  -DCMAKE_TOOLCHAIN_FILE=build/Debug/generators/conan_toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
```

Не передавайте `--output-folder=build` в `conan install` при использовании `cmake_layout`: в этом случае генераторы окажутся в `build/build/<Config>/generators`, и пути выше перестанут работать.
