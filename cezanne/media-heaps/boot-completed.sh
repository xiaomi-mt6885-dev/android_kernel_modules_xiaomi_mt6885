#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Retry the same strict checks after ueventd and late module loading.
exec /system/bin/sh "${0%/*}/post-fs-data.sh"
