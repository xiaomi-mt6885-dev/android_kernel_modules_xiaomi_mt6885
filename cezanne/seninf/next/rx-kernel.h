/* SPDX-License-Identifier: GPL-2.0-only */
#include "rx-abi.h"
#include "rx.h"

static_assert(SEN_ISP_CLK == 0xc0047350);
static_assert(SEN_CSI_CLK == 0xc0047355);
static_assert(sizeof(struct rx_pair) == 656);
static_assert(RX_PORTS * 4096 == SEN_LEN);

/* The base driver enforces one open file and holds its mapping until the
 * final reference is gone. Publish its sample only after a successful open.
 */
static struct rx_pair receiver;
static bool meter_fault;

static int rx_measure(unsigned int __user *arg)
{
	static const struct {
		unsigned int reg, len;
	} ranges[] = { { RX_MISC, 4 }, { RX_DBG, 4 }, { RX_CAL, 8 } };
	unsigned int id, khz = 0, i;
	int ret;

	if (!capable(CAP_SYS_ADMIN))
		return -EPERM;
	if (get_user(id, arg))
		return -EFAULT;
	mutex_lock(&sen_mutex);
	__pm_stay_awake(hw.wake);
	ret = preflight(&hw);
	if (ret)
		goto out;
	for (i = 0; i < ARRAY_SIZE(ranges); i++) {
		if (!request_mem_region(0x10000000 + ranges[i].reg, ranges[i].len,
					KBUILD_MODNAME)) {
			ret = -EBUSY;
			goto release;
		}
	}
	ret = rx_meter(&hw, id, &khz, &meter_fault);
	if (!ret)
		ret = preflight(&hw);
release:
	while (i) {
		--i;
		release_mem_region(0x10000000 + ranges[i].reg, ranges[i].len);
	}
out:
	__pm_relax(hw.wake);
	mutex_unlock(&sen_mutex);
	if (ret)
		return ret;
	return put_user(khz, arg);
}
