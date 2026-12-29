################################################################################
#
# astro-clock
#
################################################################################

ASTRO_CLOCK_VERSION = 1.0
ASTRO_CLOCK_SITE = $(BR2_EXTERNAL_POLYGLOT_OS_PATH)/../src/astro-clock
ASTRO_CLOCK_SITE_METHOD = local
ASTRO_CLOCK_LICENSE = MIT

define ASTRO_CLOCK_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) \
		CC="$(TARGET_CC)" \
		CXX="$(TARGET_CXX)" \
		CFLAGS="$(TARGET_CFLAGS) -O2 -std=c99" \
		CXXFLAGS="$(TARGET_CXXFLAGS) -O2 -std=c++17 -fno-exceptions -fno-rtti" \
		EPH_DIR="$(BR2_EXTERNAL_POLYGLOT_OS_PATH)/../vendor/ephemera" \
		BUILD_DIR="$(@D)/build"
endef

define ASTRO_CLOCK_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/build/astro-clock $(TARGET_DIR)/usr/bin/astro-clock
endef

$(eval $(generic-package))
