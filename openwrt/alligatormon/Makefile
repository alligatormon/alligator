include $(TOPDIR)/rules.mk

# Sources come from a checkout with submodules: CI unpacks its tarball into
# $(TOPDIR)/alligatormon-src, a local SDK container can mount the tree at /src.
# A GitHub tag tarball does not contain avrl, amtail, libfyaml or picohttpparser.
ALLIGATOR_SRC?=$(patsubst %/src/CMakeLists.txt,%,$(firstword $(wildcard \
	$(TOPDIR)/alligatormon-src/src/CMakeLists.txt \
	/src/src/CMakeLists.txt \
	$(realpath $(CURDIR)/../..)/src/CMakeLists.txt)))

PKG_NAME:=alligatormon
PKG_VERSION:=$(if $(ALLIGATOR_SRC),$(shell sed -n 's/^set(VERSION \(.*\))/\1/p' $(ALLIGATOR_SRC)/src/CMakeLists.txt))
PKG_RELEASE:=1

PKG_LICENSE:=Apache-2.0
PKG_LICENSE_FILES:=LICENSE
PKG_MAINTAINER:=Alligator Maintainers <amoshi.mandrakeuser@gmail.com>
PKG_URL:=https://github.com/alligatormon/alligator

PKG_BUILD_PARALLEL:=1
PKG_INSTALL:=1

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/cmake.mk

define Package/alligatormon
  SECTION:=utils
  CATEGORY:=Utilities
  TITLE:=System and software metrics aggregator
  URL:=$(PKG_URL)
  DEPENDS:=+libopenssl +libuv +jansson +libmaxminddb +libxxhash +zlib +libpcre2 +libatasmart +libuuid
endef

define Package/alligatormon/description
  Alligator is an aggregator for system and software metrics.
  This OpenWrt 25.12 build uses PCRE2 and excludes PostgreSQL, Kafka,
  systemd, libvirt and eBPF integrations that are not available in the SDK.
endef

define Package/alligatormon/conffiles
/etc/alligator.conf
endef

CMAKE_SOURCE_SUBDIR:=src
CMAKE_OPTIONS+= \
	-DENABLE_BPF=OFF \
	-DENABLE_POSTGRESQL=OFF \
	-DENABLE_KAFKA=OFF \
	-DENABLE_SYSTEMD=OFF \
	-DENABLE_LIBVIRT=OFF \
	-DALLIGATOR_BUILD_TESTS=OFF \
	-DALLIGATOR_SYSTEM_DEPS=ON

define Build/Prepare
	rm -rf $(PKG_BUILD_DIR)
	$(INSTALL_DIR) $(PKG_BUILD_DIR)
	$(TAR) -C $(ALLIGATOR_SRC) \
		--exclude=.git \
		--exclude=src/build \
		--exclude=src/build.old \
		--exclude=src/.cache \
		-cf - LICENSE src | $(TAR) -C $(PKG_BUILD_DIR) -xf -
	$(Build/Patch)
endef

define Package/alligatormon/install
	$(INSTALL_DIR) $(1)/usr/bin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/alligator $(1)/usr/bin/alligator

	$(INSTALL_DIR) $(1)/etc/grok-patterns
	$(INSTALL_DATA) \
		$(PKG_BUILD_DIR)/src/grok-patterns/patterns.conf \
		$(1)/etc/grok-patterns/patterns.conf

	$(INSTALL_DIR) $(1)/usr/share/alligator
	$(INSTALL_DATA) \
		$(PKG_BUILD_DIR)/src/puppeteer/puppeteer-alligator.js \
		$(1)/usr/share/alligator/puppeteer-alligator.js

	$(INSTALL_DIR) $(1)/etc
	$(INSTALL_CONF) ./files/alligator.conf $(1)/etc/alligator.conf

	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/alligator.init $(1)/etc/init.d/alligator
endef

$(eval $(call BuildPackage,alligatormon))
