// SPDX-License-Identifier: GPL-2.0-only
/* No character device. One finite power cycle on explicit request. */
#define pr_fmt(fmt) "j10-sen-test: " fmt
#include "j10-sen-hw.h"

static unsigned int stage;
module_param(stage, uint, 0400);
MODULE_PARM_DESC(stage, "0: preflight only, 1: CAM power cycle, 2: read SENINF MUX");

static int __init sen_test(void)
{
	struct sen s = {};
	int ret, off;

	if (stage > 2)
		return -EINVAL;
	ret = sen_map(&s, stage == 2);
	if (ret) {
		pr_err("acquire failed: %d\n", ret);
		goto out;
	}
	__pm_stay_awake(s.wake);
	sen_log(&s, "start");
	pr_info("PLL uni=%08x/%08x/%08x main=%08x/%08x tvd=%08x/%08x top=%08x/%08x/%08x/%08x\n",
		rd(&s, PLL, 0x308), rd(&s, PLL, 0x30c), rd(&s, PLL, 0x314),
		rd(&s, PLL, 0x340), rd(&s, PLL, 0x34c),
		rd(&s, PLL, 0x380), rd(&s, PLL, 0x38c),
		rd(&s, TOP, 0x20), rd(&s, TOP, 0x30), rd(&s, TOP, 0xb0), rd(&s, TOP, 0xc0));
	ret = stage ? sen_up(&s) : preflight(&s);
	if (ret || !stage)
		goto done;
	sen_log(&s, "powered");
	ret = ready(&s);
	if (stage == 2 && !ret) {
		ret = sen_gates(&s);
		if (!ret) {
			pr_info("CG=%08x mux=%08x/%08x/%08x\n", rd(&s, CG, 0),
				rd(&s, SEN, 0x410), rd(&s, SEN, 0x4a0), rd(&s, SEN, 0x4a8));
			ret = sen_disable(&s);
		}
	}
	off = sen_down(&s);
	if (off) {
		pr_err("power down failed: %d\n", off);
		ret = off;
	}
done:
	sen_log(&s, "end");
	pr_info("stage=%u status=%d restored=%d\n", stage, ret, !preflight(&s));
	__pm_relax(s.wake);
out:
	sen_unmap(&s);
	return ret;
}

static void __exit sen_exit(void) {}
module_init(sen_test);
module_exit(sen_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("J10 MT6885 SENINF power and register diagnostic");
