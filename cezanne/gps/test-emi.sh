#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the actual patched GPS functions with stubbed OF and MMIO calls.
set -euo pipefail
src=$(realpath -e "$1")
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -f -- "$tmp/emi.h" "$tmp/md-status.h" "$tmp/test-emi"; rmdir "$tmp"' EXIT
export TMPDIR="$tmp"
awk '/^#define (GPS_EMI_REMAP_LENGTH |GPS_EMI_BUS_BASE |GDL_IN_RANGE_BASE_SIZE\(|GPS_DL_IOMEM_NUM )/ {print}
     /^(static int gps_dl_get_reserved_memory|enum GDL_RET_STATUS gps_dl_emi_remap_phy_to_bus_addr(_inner)?|void gps_dl_hw_dep_set_dma_start|const struct gps_dl_iomem_addr_map_entry \*gps_dl_match_major_iomem)\(/ {on=1; n++}
     on {print}
     /^}/ {on=0}
     END {if (n!=5 || on) exit 1}' "$src/linux/gps_dl_linux_plat_drv.c" \
     "$src/hal/gps_dl_conn_infra.c" "$src/gps_dl_hw_dep_dma.c" > "$tmp/emi.h"
awk '/^#define GPSDL_IOC_GPS_GET_MD_STATUS / {print}
     /case GPSDL_IOC_GPS_GET_MD_STATUS:/ {on=1; n++}
     on {print}
     /break;/ {on=0}
     END {if (n!=1 || on) exit 1}' "$src/linux/gps_each_device.c" > "$tmp/md-status.h"
"${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -O1 -g -I"$tmp" \
    -fsanitize=undefined -fno-sanitize-recover=all "$here/test-emi.c" -o "$tmp/test-emi"
"$tmp/test-emi"
