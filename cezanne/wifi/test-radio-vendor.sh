#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Read-only J10 stock and ACK comparison. Don't open radio character devices.
set -eu
missing=0
echo "kernel=$(uname -r) device=$(getprop ro.product.device)"
for prop in init.svc.conninfra_loader vendor.connsys.driver.ready \
            init.svc.wlan_assistant init.svc.bluetooth-1-1 \
            init.svc.vendor.wifi_hal_legacy init.svc.wpa_supplicant; do
    printf '%s=%s\n' "$prop" "$(getprop "$prop")"
done

for name in conninfra.cfg WIFI_RAM_CODE_soc3_0_1_1.bin \
            soc3_0_patch_wmmcu_1_1_hdr.bin soc3_0_ram_wifi_1_1_hdr.bin \
            soc3_0_ram_wmmcu_1_1_hdr.bin soc3_0_ram_mcu_1_1_hdr.bin \
            soc3_0_ram_bt_1_1_hdr.bin; do
    path=/vendor/firmware/$name
    if [ -s "$path" ] && [ -r "$path" ]; then
        printf 'firmware %s %s bytes ' "$name" "$(stat -c %s -L "$path")"
        sha256sum "$path" | cut -d ' ' -f 1
    else
        echo "missing_or_unreadable=$path"
        missing=$((missing+1))
    fi
done
grep -E '^[[:space:]]*co_clock_flag[[:space:]]*=' /vendor/firmware/conninfra.cfg || :
for rc in init.conninfra init.wlan_drv init.bt_drv wlan_assistant \
          android.hardware.bluetooth@1.1-service-mediatek; do
    path=/vendor/etc/init/$rc.rc
    if [ -r "$path" ]; then
        echo "init=$rc"
        grep -E '^(service |on property:vendor.connsys.driver.ready)|^[[:space:]]+(insmod|interface) ' "$path" || :
    else
        echo "missing_or_unreadable=$path"
        missing=$((missing+1))
    fi
done
for file in /vendor/bin/conninfra_loader /vendor/bin/hw/android.hardware.bluetooth@1.1-service-mediatek \
            /vendor/lib*/hw/android.hardware.bluetooth@1.1-impl-mediatek.so \
            /vendor/bin/hw/android.hardware.wifi* /vendor/lib*/hw/android.hardware.wifi*; do
    [ ! -e "$file" ] || echo "hal=$file"
done
# A built-in driver need not have a /sys/module directory. Check platform
# bindings, class entries and vendor device nodes independently below.
for module in rfkill cfg80211 bluetooth i2c_clock j10_btif_clock btif_drv btif \
              bt_drv wlan_6885_axi \
              connfem emimpu conninfra wmt_chrdev_wifi wlan_drv_gen4m bt_drv_6885; do
    if [ -d "/sys/module/$module" ]; then
        echo "module=$module present"
    else
        echo "module=$module absent"
    fi
done
for path in /dev/rfkill /dev/conninfra /dev/conninfra_dev /dev/wmtWifi /dev/stpbt \
            /sys/class/net/wlan0 /sys/class/ieee80211/phy0 \
            /sys/class/bluetooth/hci0 /sys/bus/platform/devices/1100c000.btif/driver \
            /sys/bus/platform/devices/10226000.emimpu/driver; do
    if [ -e "$path" ]; then
        echo "node=$path present"
        case "$path" in
            */driver) echo "binding=$path $(readlink "$path")" ;;
        esac
    else
        echo "node=$path absent"
    fi
done
echo "missing_vendor_files=$missing"
test "$missing" -eq 0
