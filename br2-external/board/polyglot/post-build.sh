#!/bin/sh
set -eu
TARGET_DIR="$1"

# Ensure rcS is executable
chmod 755 "$TARGET_DIR/etc/init.d/rcS"

# Strip libstdc++ if astro-clock does not depend on it (saves ~1 MB)
rm -f "$TARGET_DIR"/usr/lib/libstdc++.so* "$TARGET_DIR"/usr/lib/libsupc++.a

# Remove unneeded docs/locales/man/etc.
rm -rf "$TARGET_DIR"/usr/share/doc "$TARGET_DIR"/usr/share/man "$TARGET_DIR"/usr/share/info
rm -rf "$TARGET_DIR"/usr/share/locale "$TARGET_DIR"/etc/ssl "$TARGET_DIR"/usr/include
rm -f "$TARGET_DIR"/etc/init.d/S* "$TARGET_DIR"/etc/init.d/rcK

echo "post-build: rootfs trimmed."
