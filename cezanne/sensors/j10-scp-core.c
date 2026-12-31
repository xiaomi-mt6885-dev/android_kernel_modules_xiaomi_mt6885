// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 v02 cold-start support. No automatic probe or userspace switch. */
#include <linux/arm-smccc.h>
#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/iopoll.h>
#include <linux/irq.h>
#include <linux/mfd/mt6359p/registers.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of_address.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/regulator/consumer.h>
#include <linux/sizes.h>

#include "j10-scp-core.h"
#include "j10-scp-hub.h"
#include "j10-scp-memory.h"
#include "j10-pins.h"
#include "mt6885-clk.h"
#include "scp_reg.h"

#include "j10-scp-checks.h"
#include "j10-scp-dt.h"
#include "j10-scp-power.h"
#include "j10-scp-meter.h"

#define SCP_DVFS_CTRL 0xc2000232U
#define SCP_SLEEP_CALI 7

static DEFINE_MUTEX(core_lock);
static bool loader_used, calibration_passed;
static struct {
	void __iomem *cfg, *clkctrl, *cfg_core0, *cfg_core1, *scpsys;
} scpreg;

static struct {
	struct platform_device *pdev;
	struct j10_scp_client client;
	struct j10_meter meter;
	struct j10_supply supply;
	struct j10_scp_link link;
	struct clk *ref;
	struct regmap *top;
	void __iomem *gpio, *sram;
	u32 firmware_base, share_base;
	int irq[5];
	struct completion system, both, sleep;
	atomic_t sleeping, fault, calibrated;
	bool ref_on, owned_gate, requested, attached, released, suspended;
} scp;

static bool valid_trims(const u8 *trims)
{
	int i;

	for (i = 0; i < 3; i++)
		if (!trims[i] || trims[i] > SCP_TRIM_MAX)
			return false;
	return true;
}

/* The dynamic IPC reservation is distinct from the LK firmware mblock. */
static bool in_firmware(u32 start, u32 bytes)
{
	return start >= scp.firmware_base && bytes && bytes <= SZ_4M &&
		start - scp.firmware_base <= SZ_4M - bytes;
}

static int check_loader(void)
{
	/* stock scp_helper.h scp_region_info_st begins at TCM + 4. */
	u32 loader = readl(scp.sram + 4);
	u32 loader_len = readl(scp.sram + 8);
	u32 firmware = readl(scp.sram + 12);
	u32 firmware_len = readl(scp.sram + 16);

	if (loader_len > SCP_TCM_BYTES || !in_firmware(loader, loader_len) ||
	    !in_firmware(firmware, firmware_len))
		return -ENOEXEC;
	return 0;
}

static int check_power(struct regmap *pmic)
{
	struct j10_pmic_snapshot raw;

	if (j10_vreq_mode(scp.gpio) != 1)
		return -EHOSTDOWN;
	return j10_pmic_check(pmic, &raw);
}

static int request_ref(bool on)
{
	struct arm_smccc_res res;

	/* MTK_SIP_KERNEL_SCP_DVFS_CTRL, SCP_REQ_26M or SCP_REQ_RELEASE. */
	arm_smccc_smc(SCP_DVFS_CTRL, on, 0, 0, 0, 0, 0, 0, &res);
	return res.a0 ? -EIO : 0;
}

/* Do not switch a live parent. Only use the pinned TOP_MUX_SCP selector
 * when LK already selected clk26m. The shared PMIC provider lacks this gate.
 */
static int power_on(void)
{
	u32 cfg;
	int ret;

	ret = regmap_read(scp.top, CLK_CFG_0, &cfg);
	if (ret)
		return ret;
	if ((cfg & SCP_MUX_SEL) || clk_get_rate(scp.ref) != SCP_26M_HZ)
		return -EHOSTDOWN;
	ret = clk_prepare_enable(scp.ref);
	if (ret)
		return ret;
	scp.ref_on = true;
	if (cfg & SCP_MUX_GATE) {
		ret = regmap_write(scp.top, CLK_CFG_0_CLR, SCP_MUX_GATE);
		if (ret)
			return ret;
		scp.owned_gate = true;
	}
	ret = regmap_read(scp.top, CLK_CFG_0, &cfg);
	if (ret || (cfg & (SCP_MUX_GATE | SCP_MUX_SEL)))
		return ret ?: -EHOSTDOWN;
	ret = request_ref(true);
	if (!ret)
		scp.requested = true;
	return ret;
}

static int power_off(void)
{
	int ret = 0;
	u32 cfg;

	if (scp.requested && request_ref(false)) {
		pr_err("j10-scp: failed to release 26 MHz request\n");
		ret = -EIO;
	}
	if (scp.owned_gate && (regmap_write(scp.top, CLK_CFG_0_SET, SCP_MUX_GATE) ||
			       regmap_read(scp.top, CLK_CFG_0, &cfg) || !(cfg & SCP_MUX_GATE))) {
		pr_err("j10-scp: failed to restore SCP gate\n");
		ret = -EIO;
	}
	if (scp.ref_on)
		clk_disable_unprepare(scp.ref);
	return ret;
}

/* No nested acquisition. Boot calibration runs before publishing the
 * transport, then the hub serializes all transactions under tx_lock.
 */
static int handshake(unsigned int bit)
{
	u32 val, cmd = 0xa0 | BIT(bit);
	int ret;

	if (readl(INFRA_IRQ_SET) & 0xf)
		return -EBUSY;
	writel(cmd, INFRA_IRQ_SET);
	ret = readl_poll_timeout(INFRA_IRQ_SET, val,
				 (val & 0xf0) != 0xa0 || !(val & BIT(bit)), 10, 1000000);
	writel(cmd, INFRA_IRQ_CLEAR);
	if (ret)
		return ret;
	if ((val & 0xf0) != 0xa0) {
		pr_err("j10-scp: awake request bit=%u invalid status=%#x\n", bit, val);
		return -EPROTO;
	}
	return 0;
}

static void fault(int error)
{
	if (atomic_cmpxchg(&scp.fault, 0, error))
		return;
	complete(&scp.system);
	complete(&scp.both);
	complete(&scp.sleep);
	scp.client.fault(scp.client.priv, error);
}

static int lock_scp(void)
{
	int ret = atomic_read(&scp.fault);

	if (!ret)
		ret = handshake(AP_AWAKE_LOCK);
	if (ret)
		fault(ret);
	return ret;
}

static int awake(void *priv)
{
	if (!atomic_read(&scp.calibrated))
		return -EAGAIN;
	return lock_scp();
}

static void relax(void *priv)
{
	int ret = handshake(AP_AWAKE_UNLOCK);

	if (ret)
		fault(ret);
}

static void system_ready(void *priv)
{
	complete(&scp.system);
}

static void both_ready(void *priv)
{
	complete(&scp.both);
}

/* Stock mtk_mbox_isr calls the SPM hook after RX and before W1C. */
static void clear_spm(void)
{
	writel(1, SCP_TO_SPM_REG);
}

/* Mask unknown level IRQs without acknowledging unsupported pins. */
static irqreturn_t mailbox(int irq, void *data)
{
	unsigned int box = (int *)data - scp.irq;
	const struct j10_scp_mbox *mb = &scp.link.mbox[box];
	u32 status = readl(mb->clr), consumed;
	bool ack_sleep;
	u32 ancillary = 0;

	if (!status)
		return IRQ_NONE;
	ack_sleep = box == 1 && (status & BIT(J10_SLEEP_ACK_BIT)) &&
		    atomic_cmpxchg(&scp.sleeping, 1, 0) == 1;
	if (ack_sleep) {
		readl(mb->base + J10_SLEEP_ACK_BIT * 8);
		ancillary = BIT(J10_SLEEP_ACK_BIT);
	}
	if (box == 3 && (status & BIT(J10_LOGGER_BIT))) {
		u32 cmd = readl(mb->base + J10_LOGGER_BIT * 8);

		/* The bounded session never enables DRAM logging. Consume the
		 * v02 announcement or wakeup without using firmware-provided
		 * offsets, writing TCM or advertising a log buffer.
		 */
		if (cmd == J10_LOGGER_INIT || cmd == J10_LOGGER_WAKEUP)
			ancillary = BIT(J10_LOGGER_BIT);
		if (cmd == J10_LOGGER_INIT)
			pr_info("j10-scp: logger announced, logging disabled\n");
		if (!ancillary)
			pr_err("j10-scp: unsupported logger command %#x\n", cmd);
	}
	consumed = j10_scp_hub_irq(box, status);
	status &= ~consumed;
	if (ancillary) {
		if (!consumed)
			clear_spm();
		writel(ancillary, mb->clr);
		readl(mb->clr);
		status &= ~ancillary;
		if (ack_sleep)
			complete(&scp.sleep);
	}
	if (status) {
		pr_err("j10-scp: unhandled mbox%u status=%#x\n", box, status);
		disable_irq_nosync(irq);
		fault(-EPROTO);
	}
	return IRQ_HANDLED;
}

static int wait_for_scp(struct completion *done, unsigned int timeout)
{
	if (!wait_for_completion_timeout(done, msecs_to_jiffies(timeout)))
		return -ETIMEDOUT;
	return atomic_read(&scp.fault);
}

static int sync_trims(void)
{
	const struct j10_scp_mbox *mb = &scp.link.mbox[1];
	void __iomem *tx = mb->base + J10_SLEEP_TX_BIT * 8;
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(j10_osc); i++) {
		ret = lock_scp();
		if (ret)
			return ret;
		if ((readl(mb->set) & BIT(J10_SLEEP_TX_BIT)) ||
		    (readl(mb->clr) & BIT(J10_SLEEP_ACK_BIT))) {
			relax(NULL);
			return -EBUSY;
		}
		reinit_completion(&scp.sleep);
		atomic_set(&scp.sleeping, 1);
		writel(SCP_SLEEP_CALI, tx);
		writel(j10_osc[i].mhz | ((u32)scp.client.trims[i] << 16), tx + 4);
		writel(BIT(J10_SLEEP_TX_BIT), mb->set);
		relax(NULL);
		ret = wait_for_scp(&scp.sleep, 500);
		if (ret)
			return ret;
	}
	if (!(readl(CLK_SW_SEL) & ((CLK_SW_SEL_O_ULPOSC_CORE |
				    CLK_SW_SEL_O_ULPOSC_PERI) << CLK_SW_SEL_O_BIT)))
		return -EHOSTDOWN;
	return 0;
}

/* CLR and SET are write-one aliases. Capture the rest of the state before
 * drawing any conclusion from the undocumented SET readback.
 */
static void snapshot_reset(void)
{
	pr_info("j10-scp: clr=%#x/%#x set=%#x/%#x status=%#x/%#x pc=%#x/%#x\n",
		readl(R_CORE0_SW_RSTN_CLR), readl(R_CORE1_SW_RSTN_CLR),
		readl(R_CORE0_SW_RSTN_SET), readl(R_CORE1_SW_RSTN_SET),
		readl(R_CORE0_STATUS), readl(R_CORE1_STATUS),
		readl(R_CORE0_MON_PC), readl(R_CORE1_MON_PC));
	pr_info("j10-scp: wdt=%#x/%#x reboot=%#x/%#x dram=%d/%#x loader=%d len=%#x/%#x\n",
		readl(R_CORE0_WDT_IRQ), readl(R_CORE1_WDT_IRQ),
		readl(SCP_GPR_CORE0_REBOOT), readl(SCP_GPR_CORE1_REBOOT),
		!!readl(DRAM_RESV_ADDR_REG), readl(DRAM_RESV_SIZE_REG),
		check_loader(), readl(scp.sram + 8), readl(scp.sram + 16));
	pr_info("j10-scp: sel=%#x en=%#x core=%#x on=%#x mbox=%#x/%#x/%#x/%#x\n",
		readl(CLK_SW_SEL), readl(CLK_ENABLE), readl(CLK_HIGH_CORE),
		readl(CLK_ON_CTRL), readl(scp.link.mbox[1].clr) | readl(scp.link.mbox[1].set),
		readl(scp.link.mbox[2].clr) | readl(scp.link.mbox[2].set),
		readl(scp.link.mbox[3].clr) | readl(scp.link.mbox[3].set),
		readl(scp.link.mbox[4].clr) | readl(scp.link.mbox[4].set));
}

/* Stock v02 releases reset with a write to CLR. It never polls the
 * low bit of SET. Both aliases read 0xff00 on a cold J10 after LK.
 * Accept that board state only together with the parked clocks, no
 * execution, the intact LK layout and no published IPC reservation.
 */
static int check_cold(void)
{
	int i, ret;

	if (readl(R_CORE0_SW_RSTN_CLR) != 0xff00 || readl(R_CORE1_SW_RSTN_CLR) != 0xff00 ||
	    readl(R_CORE0_SW_RSTN_SET) != 0xff00 || readl(R_CORE1_SW_RSTN_SET) != 0xff00 ||
	    readl(R_CORE0_STATUS) || readl(R_CORE1_STATUS) ||
	    readl(R_CORE0_MON_PC) || readl(R_CORE1_MON_PC) ||
	    readl(R_CORE0_WDT_IRQ) || readl(R_CORE1_WDT_IRQ) ||
	    readl(SCP_GPR_CORE0_REBOOT) || readl(SCP_GPR_CORE1_REBOOT) ||
	    readl(DRAM_RESV_ADDR_REG) || readl(DRAM_RESV_SIZE_REG) ||
	    readl(CLK_SW_SEL) != BIT(CLK_SW_SEL_O_BIT) || readl(CLK_ENABLE) ||
	    readl(CLK_HIGH_CORE) || readl(CLK_ON_CTRL) != BIT(HIGH_FINAL_VAL_BIT))
		return -EBUSY;
	ret = check_loader();
	if (ret)
		return ret;
	for (i = 1; i <= 4; i++)
		if (readl(scp.link.mbox[i].clr) || readl(scp.link.mbox[i].set))
			return -EBUSY;
	return 0;
}

static int check_and_tune(void)
{
	int ret;

	ret = check_cold();
	if (!ret) {
		usleep_range(1000, 1500);
		ret = check_cold();
	}
	if (ret) {
		snapshot_reset();
		return ret;
	}
	if (scp.client.claim_meter) {
		ret = scp.client.claim_meter(scp.client.priv);
		if (ret)
			return ret;
		pr_info("j10-scp: osc2 sel=%#x en=%#x core=%#x on=%#x\n",
			readl(CLK_SW_SEL), readl(CLK_ENABLE), readl(CLK_HIGH_CORE),
			readl(CLK_ON_CTRL));
		ret = j10_measure(scp.meter, scp.client.trims);
		scp.client.release_meter(scp.client.priv);
		if (!ret)
			ret = check_cold();
		if (ret) {
			pr_err("j10-scp: measurement or restore failed (%d)\n", ret);
			snapshot_reset();
			return ret;
		}
	}
	return 0;
}

static int boot(void)
{
	int i, ret;

	ret = j10_scp_hub_start(&scp.link);
	if (ret)
		return ret;
	scp.attached = true;
	writel(scp.share_base, DRAM_RESV_ADDR_REG);
	writel(3 * SZ_1M, DRAM_RESV_SIZE_REG);
	if (readl(DRAM_RESV_ADDR_REG) != scp.share_base ||
	    readl(DRAM_RESV_SIZE_REG) != 3 * SZ_1M)
		return -EIO;
	for (i = 1; i <= 4; i++)
		enable_irq(scp.irq[i]);
	/* Stock releases only core 0. Its loader starts core 1. */
	loader_used = true;
	scp.released = true;
	writel(1, R_CORE0_SW_RSTN_CLR);
	dsb(sy);
	ret = wait_for_scp(&scp.system, 8000);
	pr_info("j10-scp: system READY=%d\n", ret);
	if (!ret) {
		ret = sync_trims();
		pr_info("j10-scp: trim sync=%d\n", ret);
	}
	if (!ret) {
		ret = wait_for_scp(&scp.both, 8000);
		pr_info("j10-scp: CHRE READY=%d\n", ret);
	}
	if (!ret) {
		atomic_set(&scp.calibrated, 1);
		ret = j10_scp_hub_configure();
		pr_info("j10-scp: FIFO configure=%d\n", ret);
	}
	if (ret)
		snapshot_reset();
	return ret ?: atomic_read(&scp.fault);
}

/* CCF and SSHUB remain owned for the lifetime of the firmware. Only
 * drop the boot resource request after traffic and IRQs are quiescent.
 * Leave both cores running on their calibrated oscillators.
 */
static int set_sleep(bool suspend)
{
	int i, ret;

	if (scp.suspended == suspend)
		return 0;
	if (suspend) {
		atomic_set(&scp.calibrated, 0);
		j10_scp_hub_drain();
		for (i = 1; i <= 4; i++)
			disable_irq(scp.irq[i]);
		ret = atomic_read(&scp.fault);
		if (!ret && !(readl(CLK_SW_SEL) & (CLK_SW_SEL_O_ULPOSC_CORE <<
						    CLK_SW_SEL_O_BIT)))
			ret = -EBUSY;
		if (!ret)
			ret = request_ref(false);
		if (!ret) {
			scp.requested = false;
			scp.suspended = true;
			return 0;
		}
	} else {
		ret = request_ref(true);
		if (ret)
			ret = request_ref(true);
		if (ret)
			return ret;
		scp.requested = true;
		scp.suspended = false;
		if (readl(R_CORE0_SW_RSTN_SET) != 0xff01 ||
		    readl(R_CORE1_SW_RSTN_SET) != 0xff01 ||
		    readl(DRAM_RESV_ADDR_REG) != scp.share_base ||
		    readl(DRAM_RESV_SIZE_REG) != 3 * SZ_1M)
			ret = -EHOSTDOWN;
	}
	/* Also restore traffic if suspend was rejected. */
	if (suspend || !ret)
		atomic_set(&scp.calibrated, 1);
	for (i = 1; i <= 4; i++)
		enable_irq(scp.irq[i]);
	return ret;
}

int j10_scp_core_sleep(struct platform_device *pdev, bool suspend)
{
	int ret;

	mutex_lock(&core_lock);
	if (!pdev || scp.pdev != pdev || !scp.released || !scp.attached)
		ret = -ENODEV;
	else
		ret = set_sleep(suspend);
	mutex_unlock(&core_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_scp_core_sleep);

static int shutdown_hw(void)
{
	int i;

	atomic_set(&scp.calibrated, 0);
	if (scp.suspended) {
		/* An unsuccessful resume leaves the IRQs masked. The prepared
		 * 26 MHz parent and SSHUB still belong to us throughout stop.
		 */
		if (!request_ref(true))
			scp.requested = true;
		else
			pr_err("j10-scp: stop with CCF parent only, 26 MHz vote failed\n");
	}
	if (scp.released && !scp.suspended)
		for (i = 1; i <= 4; i++)
			disable_irq(scp.irq[i]);
	if (scp.attached)
		j10_scp_hub_stop(&scp.link);
	if (scp.released) {
		u32 status;

		/* Match the stock bounded idle wait before asserting reset. */
		if (readl_poll_timeout(R_CORE0_STATUS, status,
				       (status & readl(R_CORE1_STATUS) & B_CORE_HALT),
				       20000, 1000000))
			pr_warn("j10-scp: idle timeout, asserting reset\n");
		writel(1, R_CORE0_SW_RSTN_SET);
		writel(1, R_CORE1_SW_RSTN_SET);
		dsb(sy);
	}
	return power_off();
}

static int reservations(void)
{
	phys_addr_t share = scp_get_reserve_mem_phys(VOW_MEM_ID);

	if (!share || share > U32_MAX - 3 * SZ_1M + 1)
		return -ENODEV;
	scp.share_base = share;
	return j10_firmware(share, &scp.firmware_base);
}

static int map_shared(const char *path, u32 base, void __iomem **dest)
{
	struct device_node *np __free(device_node) = of_find_node_by_path(path);
	struct resource r;

	if (!np || !of_device_is_available(np) || of_address_to_resource(np, 0, &r) ||
	    r.start != base || resource_size(&r) != SZ_4K)
		return -ENODEV;
	*dest = devm_ioremap(&scp.pdev->dev, r.start, resource_size(&r));
	return *dest ? 0 : -ENOMEM;
}

static int map_scp(const char *name, u32 base, u32 size, void __iomem **dest)
{
	struct resource *r = j10_resource(scp.pdev, name, base, size);

	if (!r)
		return -EINVAL;
	*dest = devm_ioremap_resource(&scp.pdev->dev, r);
	return PTR_ERR_OR_ZERO(*dest);
}

static int map_mailbox(unsigned int i)
{
	struct j10_scp_mbox *mb = &scp.link.mbox[i];
	u32 base = 0x107fb000 + i * SZ_4K;
	char name[24];
	int ret;

	snprintf(name, sizeof(name), "mbox%u_base", i);
	ret = map_scp(name, base, 256, &mb->base);
	if (ret)
		return ret;
	snprintf(name, sizeof(name), "mbox%u_set", i);
	ret = map_scp(name, base + 0x100, 4, &mb->set);
	if (ret)
		return ret;
	snprintf(name, sizeof(name), "mbox%u_clr", i);
	ret = map_scp(name, base + 0x10c, 4, &mb->clr);
	if (ret)
		return ret;
	snprintf(name, sizeof(name), "mbox%u", i);
	ret = platform_get_irq_byname(scp.pdev, name);
	if (ret < 0)
		return ret;
	if (irq_get_trigger_type(ret) != IRQ_TYPE_LEVEL_HIGH)
		return -EINVAL;
	scp.irq[i] = ret;
	return devm_request_irq(&scp.pdev->dev, ret, mailbox, IRQF_NO_AUTOEN,
				"j10-scp", &scp.irq[i]);
}

static int map_resources(void)
{
	unsigned int i;
	int ret;

	ret = map_shared(J10_SCP_GPIO, 0x10005000, &scp.gpio);
	if (!ret)
		ret = map_shared("/scpsys@10001000", 0x10001000, &scpreg.scpsys);
	if (!ret)
		ret = map_scp("scp_sram_base", 0x10500000, SCP_TCM_BYTES, &scp.sram);
	if (!ret)
		ret = map_scp("scp_cfgreg", 0x10724000, SZ_4K, &scpreg.cfg);
	if (!ret)
		ret = map_scp("scp_clkreg", 0x10721000, SZ_4K, &scpreg.clkctrl);
	if (!ret)
		ret = map_scp("scp_cfgreg_core0", 0x10730000, SZ_4K, &scpreg.cfg_core0);
	if (!ret)
		ret = map_scp("scp_cfgreg_core1", 0x10740000, SZ_4K, &scpreg.cfg_core1);
	for (i = 1; !ret && i <= 4; i++)
		ret = map_mailbox(i);
	return ret;
}

static int find_clocks(void)
{
	struct device_node *dvfs __free(device_node) = of_find_node_by_path("/scp_dvfs");
	struct device_node *top __free(device_node) = of_find_node_by_path(J10_SCP_TOP);
	int ret;

	ret = j10_ref_check(top, dvfs);
	if (ret)
		return ret;
	scp.top = syscon_node_to_regmap(top);
	if (IS_ERR(scp.top))
		return PTR_ERR(scp.top);
	scp.ref = of_clk_get_by_name(dvfs, "clk_pll_0");
	return PTR_ERR_OR_ZERO(scp.ref);
}

static int map_meter(void)
{
	struct device_node *np __free(device_node) = of_find_node_by_path(J10_SCP_APMIXED);
	struct device *dev = &scp.pdev->dev;

	if (j10_window(np, 0x1000c000, J10_SCP_APMIXED_SIZE) ||
	    !of_device_is_compatible(np, "mediatek,apmixed"))
		return -ENODEV;
	/* TOP was verified in find_clocks(). Mapping does not enable the meter. */
	scp.meter.clkctrl = scpreg.clkctrl;
	scp.meter.top = devm_ioremap(dev, 0x10000000, SZ_4K);
	scp.meter.analog = devm_ioremap(dev, 0x1000c000, J10_SCP_APMIXED_SIZE);
	return scp.meter.top && scp.meter.analog ? 0 : -ENOMEM;
}

static int prepare_platform(void)
{
	struct device_node *node = scp.pdev->dev.of_node;
	struct device *pmic = scp.client.pmic;
	struct regmap *map;
	int ret;

	if (!j10_matches(node) ||
	    !pmic->of_node || !of_device_is_compatible(pmic->of_node, "mediatek,mt6359-pmic") ||
	    !pmic->parent)
		return -ENODEV;
	map = dev_get_regmap(pmic->parent, NULL);
	if (!map)
		return -EPROBE_DEFER;
	ret = reservations();
	if (!ret)
		ret = map_resources();
	if (!ret)
		ret = find_clocks();
	if (!ret && scp.client.claim_meter)
		ret = map_meter();
	if (ret)
		return ret;
	if (scp.client.prepare_sshub) {
		struct device *dev = &scp.pdev->dev;
		struct j10_pmic_snapshot raw;

		ret = j10_supply_dt(dev);
		if (!ret)
			ret = j10_supply_idle(map);
		if (ret)
			return ret;
		if (j10_vreq_mode(scp.gpio) != 1 ||
		    !of_device_is_compatible(pmic->parent->of_node, "mediatek,mt6885-pwrap"))
			return -EHOSTDOWN;
		scp.supply.map = map;
		scp.supply.rail = devm_regulator_get_exclusive(dev, "vcore-sshub");
		if (IS_ERR(scp.supply.rail))
			return PTR_ERR(scp.supply.rail);
		ret = j10_supply_on(&scp.supply, &raw);
		if (ret)
			return ret;
	}
	return check_power(map);
}

static int drop_platform(void)
{
	int ret = j10_supply_off(&scp.supply);

	if (ret)
		ret = j10_supply_off(&scp.supply);
	if (ret)
		pr_err("j10-scp: SSHUB regulator restore failed\n");
	if (!IS_ERR_OR_NULL(scp.ref))
		clk_put(scp.ref);
	devres_release_group(&scp.pdev->dev, &scp);
	memset(&scpreg, 0, sizeof(scpreg));
	memset(&scp, 0, sizeof(scp));
	return ret;
}

static int run_session(struct platform_device *pdev, const struct j10_scp_client *client,
		       u8 *measured)
{
	u8 result[3] = {};
	int ret, cleanup;

	if (!pdev || !client || !client->pmic ||
	    !!client->claim_meter != !!client->release_meter)
		return -EINVAL;
	if (!measured && (!client->push || !client->chre || !client->fault))
		return -EINVAL;
	if ((measured || client->prepare_sshub) && !client->claim_meter)
		return -EINVAL;
	if (client->claim_meter) {
		if (client->trims[0] || client->trims[1] || client->trims[2])
			return -EINVAL;
	} else if (!valid_trims(client->trims)) {
		return -EINVAL;
	}
	mutex_lock(&core_lock);
	if (scp.pdev || loader_used) {
		ret = scp.pdev ? -EBUSY : -EALREADY;
		goto out;
	}
	if (client->prepare_sshub && !measured && !calibration_passed) {
		ret = -EAGAIN;
		goto out;
	}
	calibration_passed = false;
	if (!devres_open_group(&pdev->dev, &scp, GFP_KERNEL)) {
		ret = -ENOMEM;
		goto out;
	}
	scp.pdev = pdev;
	scp.client = *client;
	scp.link = (struct j10_scp_link) {
		.priv = client->priv,
		.awake = awake,
		.relax = relax,
		.before_clear = clear_spm,
		.system_ready = system_ready,
		.ready = both_ready,
		.push = client->push,
		.chre = client->chre,
	};
	init_completion(&scp.system);
	init_completion(&scp.both);
	init_completion(&scp.sleep);
	atomic_set(&scp.fault, 0);
	atomic_set(&scp.calibrated, 0);
	atomic_set(&scp.sleeping, 0);
	ret = prepare_platform();
	devres_close_group(&pdev->dev, &scp);
	if (!ret) {
		ret = power_on();
		if (!ret)
			ret = check_and_tune();
		if (!ret && measured)
			memcpy(result, scp.client.trims, sizeof(result));
		if (!ret && !measured)
			ret = boot();
		if (ret || measured) {
			cleanup = shutdown_hw();
			ret = cleanup ?: ret;
		}
	}
	if (ret || measured) {
		cleanup = drop_platform();
		ret = cleanup ?: ret;
	}
	if (!ret && measured) {
		memcpy(measured, result, sizeof(result));
		calibration_passed = client->prepare_sshub;
	}
out:
	mutex_unlock(&core_lock);
	return ret;
}

int j10_scp_core_calibrate(struct platform_device *pdev, const struct j10_scp_client *client,
			   u8 trims[3])
{
	if (!trims || !client || !client->prepare_sshub)
		return -EINVAL;
	return run_session(pdev, client, trims);
}
EXPORT_SYMBOL_GPL(j10_scp_core_calibrate);

int j10_scp_core_start(struct platform_device *pdev, const struct j10_scp_client *client)
{
	return run_session(pdev, client, NULL);
}
EXPORT_SYMBOL_GPL(j10_scp_core_start);

void j10_scp_core_stop(struct platform_device *pdev)
{
	mutex_lock(&core_lock);
	if (pdev && pdev == scp.pdev) {
		shutdown_hw();
		drop_platform();
	}
	mutex_unlock(&core_lock);
}
EXPORT_SYMBOL_GPL(j10_scp_core_stop);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne MT6885 SCP cold start, clocks and IRQ handling");
