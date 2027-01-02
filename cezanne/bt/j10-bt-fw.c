// SPDX-License-Identifier: GPL-2.0-only
/* The J10 vendor ramdisk goes away before Android opens /dev/stpbt. */
#include <linux/firmware.h>
#include <linux/module.h>
#include <linux/of.h>

static const struct {
	const char *name;
	size_t size;
} files[] = {
	{ "conninfra.cfg", 17 },
	{ "BT_FW.cfg", 443 },
	{ "soc3_0_ram_mcu_1_1_hdr.bin", 166784 },
	{ "soc3_0_ram_bt_1_1_hdr.bin", 671456 },
};

static const struct firmware *pinned[ARRAY_SIZE(files)];

static void j10_bt_fw_release(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(pinned); i++) {
		release_firmware(pinned[i]);
		pinned[i] = NULL;
	}
}

static int __init j10_bt_fw_init(void)
{
	unsigned int i;
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne"))
		return -ENODEV;

	/* Leave one reference per name so later request_firmware() calls
	 * can use the normal ACK firmware cache after the root switch.
	 */
	for (i = 0; i < ARRAY_SIZE(files); i++) {
		ret = request_firmware_direct(&pinned[i], files[i].name, NULL);
		if (!ret && pinned[i]->size != files[i].size)
			ret = -EINVAL;
		if (ret) {
			pr_err("j10-bt-fw: failed to retain %s (%d)\n", files[i].name, ret);
			j10_bt_fw_release();
			return ret;
		}
	}

	pr_info("j10-bt-fw: retained %u files\n", i);
	return 0;
}

module_init(j10_bt_fw_init);
module_exit(j10_bt_fw_release);
MODULE_DESCRIPTION("Cezanne Bluetooth and ConnInfra firmware cache");
MODULE_LICENSE("GPL");
