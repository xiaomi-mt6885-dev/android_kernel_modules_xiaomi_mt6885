/* SPDX-License-Identifier: GPL-2.0-only */
/* The boot ramdisk disappears at switch_root. Keep the three immutable
 * speaker protection files until the external DSP module is unloaded. */
static const char * const j10_files[] = {
	"cs35l41-dsp1-spk-prot.wmfw",
	"cs35l41-dsp1-spk-prot.bin",
	"RCV-cs35l41-dsp1-spk-prot.bin",
};
static const struct firmware *j10_fw[ARRAY_SIZE(j10_files)];

static void j10_release(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(j10_files); i++)
		release_firmware(j10_fw[i]);
}
module_exit(j10_release);

static int __init j10_cache(void)
{
	unsigned int i;
	int ret;

	for (i = 0; i < ARRAY_SIZE(j10_files); i++) {
		ret = request_firmware_direct(&j10_fw[i], j10_files[i], NULL);
		if (ret) {
			pr_err("J10: missing %s: %d\n", j10_files[i], ret);
			j10_release();
			return ret;
		}
	}
	pr_info("J10: cached CS35L41 speaker and receiver protection\n");
	return 0;
}
module_init(j10_cache);
