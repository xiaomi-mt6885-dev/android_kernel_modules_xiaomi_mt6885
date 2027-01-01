#!/system/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# Capture a suspected stall before waking the panel or restarting the composer.
drm=/sys/class/drm/card0-DSI-1/j10_drm_snapshot
gpu=/sys/devices/platform/13000000.mali/j10_jm
if [ ! -r "$drm" ] || [ ! -r "$gpu" ]; then
    echo "Need readable J10 DRM and Mali snapshot nodes" >&2
    exit 1
fi

status=0
for n in 1 2 3; do
    [ "$n" = 1 ] || sleep 1
    echo "sample=$n uptime=$(cut -d' ' -f1 /proc/uptime) sf=$(pidof surfaceflinger) hwc=$(getprop init.svc_debug_pid.vendor.hwcomposer-2-3)"
    echo "brightness=$(cat /sys/class/leds/lcd-backlight/brightness)"
    cat "$drm" "$gpu" || status=1
done
timeout 2 dumpsys display | grep -E 'mDisplayReadyLocked=|mScreenState=|mScreenReady=|mActualState=|mActualBacklight=|mStateChangeInProgress=' || status=1
exit "$status"
