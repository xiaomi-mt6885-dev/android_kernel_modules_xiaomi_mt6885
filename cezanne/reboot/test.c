// SPDX-License-Identifier: GPL-2.0-only
/* Test the notifier against a mock locked RTC and a shadow PDN1 register. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
#undef static_assert
#define static_assert(expr) _Static_assert(expr, #expr)
#define BIT(n) (1U << (n))
#define IORESOURCE_MEM 1
#define IORESOURCE_DISABLED 2
#define IORESOURCE_UNSET 4
#define resource_size(r) ((r)->end - (r)->start + 1)
#define SYS_RESTART 1
#define NOTIFY_DONE 0
#define __init
#define __exit
#define module_init(x)
#define module_exit(x)
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define pr_err(fmt, e) (last_error = (e))
#define pr_notice(fmt) (successes++)

struct notifier_block {
	int (*notifier_call)(struct notifier_block *, unsigned long, void *);
};
struct device_node { const char *compatible; };
struct device { struct device_node *of_node; struct device *parent; };
struct platform_device { struct device dev; };
struct resource { unsigned int start, end, flags; };
struct regmap { unsigned int pdn, shadow; };
struct mtk_rtc_data { unsigned int wrtgr; };
struct mt6397_rtc {
	unsigned int addr_base;
	struct regmap *regmap;
	struct mtk_rtc_data *data;
	bool lock;
};

static struct device_node mock_np = { "mediatek,mt6359p-rtc" }, pn = { "mediatek,mt6359-pmic" };
static struct device wrap, pmic = { &pn, &wrap };
static struct platform_device mock_pdev = { { &mock_np, &pmic } };
static struct resource mock_res = { 0x588, 0x5c3, IORESOURCE_MEM };
static struct regmap map, other;
static struct mtk_rtc_data data = { 0x3a };
static struct mt6397_rtc mock_rtc = { 0x588, &map, &data, false };
static struct notifier_block *active;
static bool board = true, soc = true, bound = true, locked, available = true;
static unsigned int mock_base = 0x580, refs, nodes, calls, successes;
static const char *driver = "mt6397-rtc";
static int last_error, fault;

static bool of_machine_is_compatible(const char *s)
{
	if (!strcmp(s, "xiaomi,cezanne"))
		return board;
	assert(!strcmp(s, "mediatek,mt6885"));
	return soc;
}

static struct device_node *of_find_node_by_path(const char *s)
{
	assert(!strcmp(s, "/pwrap@10026000/mt6359-pmic/mt6359_rtc"));
	nodes++;
	return &mock_np;
}

#define of_device_is_available(n) (available)
#define of_device_is_compatible(n, s) (!strcmp((n)->compatible, s))
#define of_property_read_u32(n, k, v) (assert(!strcmp(k, "base")), *(v) = mock_base, 0)
#define of_find_device_by_node(n) (assert(n == &mock_np), refs++, &mock_pdev)
#define of_node_put(n) (assert(nodes-- && n == &mock_np))
#define put_device(d) (assert(refs-- && d == &mock_pdev.dev))
#define device_trylock(d) (locked ? false : (locked = true))
#define device_is_bound(d) (bound)
#define dev_driver_string(d) (driver)
#define platform_get_resource(p, t, i) (assert(t == IORESOURCE_MEM && i == 0), &mock_res)
#define platform_get_drvdata(p) (&mock_rtc)
#define dev_get_regmap(d, k) (assert(d == &wrap), &map)
#define device_unlock(d) (assert(locked), locked = false)
#define mutex_trylock(p) (*(p) ? false : (*(p) = true))
#define mutex_unlock(p) (assert(*(p)), *(p) = false)
#define register_reboot_notifier(n) (assert(!active), active = n, 0)
#define unregister_reboot_notifier(n) (assert(active == n), active = NULL)

static void check_access(struct regmap *m, unsigned int step)
{
	assert(m == &map && refs == 1 && locked && mock_rtc.lock && ++calls == step);
}

static int regmap_read(struct regmap *m, unsigned int reg, unsigned int *v)
{
	if (reg == 0x588) {
		check_access(m, 1);
		*v = fault == 6 ? BIT(6) : 0;
	} else {
		assert(reg == 0x5b4);
		check_access(m, 5);
		*v = m->pdn;
	}
	return (int)calls == fault ? -EIO : 0;
}

static int regmap_update_bits(struct regmap *m, unsigned int reg, u32 mask, u32 val)
{
	check_access(m, 2);
	assert(reg == 0x5b4 && mask == BIT(13) && val == mask);
	if (fault == 2)
		return -EIO;
	m->shadow = (m->pdn & ~mask) | val;
	return 0;
}

static int regmap_write(struct regmap *m, unsigned int reg, unsigned int v)
{
	check_access(m, 3);
	assert(reg == 0x5c2 && v == 1);
	if (fault == 3)
		return -EIO;
	if (fault != 7)
		m->pdn = m->shadow;
	return 0;
}

#define regmap_read_poll_timeout(m, r, v, cond, delay, timeout) ({ \
	check_access(m, 4); \
	assert((r) == 0x588 && (delay) == 10 && (timeout) == 500000); \
	(v) = BIT(6); assert(!(cond)); (v) = 0; assert(cond); \
	fault == 4 ? -ETIMEDOUT : 0; \
})

#include "j10-reboot.c"

static void notify(unsigned int event, char *cmd, int err, unsigned int count)
{
	bool dev_held = locked, rtc_held = mock_rtc.lock;
	unsigned int before = successes;

	calls = last_error = 0;
	assert(active->notifier_call(active, event, cmd) == NOTIFY_DONE);
	assert(!refs && !nodes && locked == dev_held && mock_rtc.lock == rtc_held);
	assert(last_error == err && calls == count);
	assert(successes - before == (count && !err ? 1U : 0U));
}

int main(void)
{
	char *ignored[] = { NULL, "", "recovery", "normal", "charger", "fastboot",
			    "bootloader ", "bootloader,fastboot", "Bootloader" };
	unsigned int i;

	board = false;
	assert(j10_reboot_init() == -ENODEV && !active && !calls);
	board = true;
	assert(!j10_reboot_init() && active && !calls && !refs && !nodes);
	for (i = 0; i < sizeof(ignored) / sizeof(*ignored); i++)
		notify(SYS_RESTART, ignored[i], 0, 0);
	notify(2, "bootloader", 0, 0);
	notify(3, "bootloader", 0, 0);
#define REJECT(field, bad, error) do { \
	__typeof__(field) saved = field; field = (bad); \
	notify(SYS_RESTART, "bootloader", error, 0); field = saved; \
} while (0)
	REJECT(soc, false, -ENODEV);
	REJECT(available, false, -ENODEV);
	REJECT(mock_np.compatible, "wrong", -ENODEV);
	REJECT(pn.compatible, "wrong", -ENODEV);
	REJECT(mock_base, 0x588, -ENODEV);
	REJECT(bound, false, -ENODEV);
	REJECT(driver, "other", -ENODEV);
	REJECT(locked, true, -EBUSY);
	REJECT(mock_rtc.lock, true, -EBUSY);
	REJECT(mock_res.start, 0x580, -ENODEV);
	REJECT(mock_res.end, 0x5c2, -ENODEV);
	REJECT(mock_res.flags, IORESOURCE_MEM | IORESOURCE_UNSET, -ENODEV);
	REJECT(mock_res.flags, IORESOURCE_MEM | IORESOURCE_DISABLED, -ENODEV);
	REJECT(mock_rtc.addr_base, 0x580, -ENODEV);
	REJECT(mock_rtc.regmap, &other, -ENODEV);
	REJECT(mock_rtc.data, NULL, -ENODEV);
	REJECT(data.wrtgr, 0x3c, -ENODEV);
	for (fault = 1; fault <= 5; fault++)
		notify(SYS_RESTART, "bootloader", fault == 4 ? -ETIMEDOUT : -EIO, fault);
	fault = 6;
	notify(SYS_RESTART, "bootloader", -EBUSY, 1);
	fault = 7;
	map.pdn = 0;
	notify(SYS_RESTART, "bootloader", -EIO, 5);
	fault = 0;
	for (i = 0; i <= UINT16_MAX; i++) {
		map.pdn = i;
		notify(SYS_RESTART, "bootloader", 0, 5);
		assert(map.pdn == (i | BIT(13)));
	}
	j10_reboot_exit();
	assert(!active && successes == 65536);
	puts("PASS command/owner guards, fault handling and all 65536 PDN1 values");
}
