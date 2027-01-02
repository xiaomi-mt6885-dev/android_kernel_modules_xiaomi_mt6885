# MT6885 media heap permissions

The stock J10 vendor ueventd file has a rule for /dev/ion. Its system
counterpart names the two system DMA heaps. Neither configures the two
mtk_mm nodes provided by this kernel. On this ROM, media.swcodec uses the
camera group and cannot open the default root-only nodes. Screen recording
then fails during Codec2 linear block allocation.

The [v3 candidate](v3/README.md) adds a bounded service-stage retry,
mixed-state repair and permission readback. It has host coverage only.

## Archived v2

For the tested KernelSU installation, build a separate optional module
from this directory and install it with the manager.

    bash test.sh
    zip -X /tmp/cezanne-media-heaps.zip module.prop post-fs-data.sh boot-completed.sh

At post-fs-data and again at boot completion, v2 checks the vendor device, kernel release, enforcing
mode, SELinux labels, sysfs device numbers and original 0600 root-owned
nodes. Only the system UID and camera group receive read access. It leaves
the two system heaps alone. The boot script adds no init service, remount,
or SELinux rule. Disabling the module and rebooting restores the default
device permissions. A ROM that sets its own permissions takes precedence.

On the 080 hardware retest after reboot both mtk_mm nodes were 0440
system:camera before the first unlock and SELinux remained enforcing.
With the J10 virtual display setting in pack.py, a four-second 720x1600
screenrecord run reported 114 frames. Decoding at four samples per second
produced 15 distinct frames across two scrolls. Also test motion when
checking a new build. The old MDP path could encode a static gray frame.
