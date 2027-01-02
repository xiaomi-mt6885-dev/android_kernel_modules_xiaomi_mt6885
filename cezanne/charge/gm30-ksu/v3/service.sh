#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
exec /system/bin/sh "${0%/*}/boot-completed.sh" service
