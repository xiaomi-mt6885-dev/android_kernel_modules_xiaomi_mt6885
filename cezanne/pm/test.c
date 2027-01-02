// SPDX-License-Identifier: GPL-2.0-only
/* Build the real snapshot helper with a mock v1 owner. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t u32;
typedef uint64_t resource_size_t;
struct device_node { int tag; };
struct device { struct device_node *of_node; };
struct platform_device { struct device dev; };
struct resource { resource_size_t start, end; unsigned flags; };
#define IORESOURCE_MEM 1
#define IORESOURCE_DISABLED 2
#define IORESOURCE_UNSET 4
#define MODULE_LICENSE(x)
#define MODULE_DESCRIPTION(x)
#define EXPORT_SYMBOL_GPL(x)
#define resource_size(r) ((r)->end - (r)->start + 1)

static struct device_node node, other;
static struct platform_device owner = { .dev.of_node = &node };
static struct resource regs[] = {
	{ 0x10301000, 0x1030c7ff, IORESOURCE_MEM },
	{ 0x1031fec0, 0x1031ff5f, IORESOURCE_MEM }
};
static bool machine = true, soc = true, bound = true, locked;
static bool available = true, compatible = true, present = true;
static unsigned int reads, refs, raw[40];
static int rc;
static const char *driver = "mcupm";
static bool skip_copy;

static bool of_machine_is_compatible(const char *s)
{
	if (!strcmp(s, "xiaomi,cezanne"))
		return machine;
	assert(!strcmp(s, "mediatek,mt6885"));
	return soc;
}

static struct resource *platform_get_resource_byname(struct platform_device *p,
						     int type, const char *s)
{
	assert(p == &owner && type == IORESOURCE_MEM);
	if (!strcmp(s, "mcupm_base"))
		return &regs[0];
	assert(!strcmp(s, "mbox3_base"));
	return present ? &regs[1] : NULL;
}

static bool device_trylock(struct device *d)
{
	assert(d == &owner.dev);
	if (locked)
		return false;
	return locked = true;
}

static void device_unlock(struct device *d)
{
	assert(locked && d == &owner.dev);
	locked = false;
}

static bool device_is_bound(struct device *d)
{
	assert(locked && d == &owner.dev);
	return bound;
}

static const char *dev_driver_string(struct device *d)
{
	assert(locked && d == &owner.dev);
	return driver;
}

static bool of_device_is_available(struct device_node *np)
{
	return np && available;
}

static bool of_device_is_compatible(struct device_node *np, const char *s)
{
	assert(np && !strcmp(s, "mediatek,mcupm"));
	return compatible;
}

static struct device_node *of_find_node_by_path(const char *s)
{
	assert(!strcmp(s, "/mcupm@10300000"));
	refs++;
	return &node;
}

static void of_node_put(struct device_node *np)
{
	assert(refs && np == &node);
	refs--;
}

#include "j10-mcupm-status.c"

static int read_one(unsigned int box, unsigned int slot, void *data, unsigned int words)
{
	assert(locked && box == 3 && slot == 8 && words == 1);
	reads++;
	if (!skip_copy)
		memcpy(data, &raw[slot], 4);
	return rc;
}

static void check(int expected, unsigned int count)
{
	struct j10_mcupm_sample s = { .task = 3, .task_ready = true };
	unsigned int before = reads;
	bool held = locked;

	assert(j10_mcupm_v1_snapshot(&owner, read_one, &s) == expected);
	assert(locked == held && !refs && reads - before == count);
	assert(s.task == (expected ? UINT32_MAX : raw[8]));
	assert(s.task_ready == (!expected && (raw[8] == 2 || raw[8] == 3)));
}

int main(void)
{
	struct j10_mcupm_sample sample = { 3, true };
	unsigned int i;

	assert(j10_mcupm_v1_snapshot(NULL, read_one, &sample) == -EINVAL);
	assert(!sample.task_ready && sample.task == UINT32_MAX);
	assert(j10_mcupm_v1_snapshot(&owner, NULL, &sample) == -EINVAL);
	assert(j10_mcupm_v1_snapshot(&owner, read_one, NULL) == -EINVAL);
	locked = true;
	check(-EBUSY, 0);
	locked = false;
#define REJECT(flag) do { flag = false; check(-ENODEV, 0); flag = true; } while (0)
	REJECT(machine);
	REJECT(soc);
	REJECT(bound);
	REJECT(available);
	REJECT(compatible);
	REJECT(present);
	driver = "mcupm_v3";
	check(-ENODEV, 0);
	driver = "mcupm";
	owner.dev.of_node = NULL;
	check(-ENODEV, 0);
	owner.dev.of_node = &other;
	check(-ENODEV, 0);
	owner.dev.of_node = &node;
	for (i = 0; i < 2; i++) {
		regs[i].start += 4;
		regs[i].end += 4;
		check(-ENODEV, 0);
		regs[i].start -= 4;
		check(-ENODEV, 0);
		regs[i].end -= 4;
		regs[i].flags |= IORESOURCE_DISABLED;
		check(-ENODEV, 0);
		regs[i].flags = IORESOURCE_MEM | IORESOURCE_UNSET;
		check(-ENODEV, 0);
		regs[i].flags = IORESOURCE_MEM;
	}
	assert(!reads);
	raw[8] = 2;
	rc = -ETIMEDOUT;
	check(-ETIMEDOUT, 1);
	rc = 1;
	check(-EIO, 1);
	rc = 0;
	skip_copy = true;
	check(-EPROTO, 1);
	skip_copy = false;
	for (i = 0; i <= UINT16_MAX; i++) {
		raw[8] = i;
		check(i > 5 ? -EPROTO : 0, 1);
	}
	raw[8] = UINT32_MAX;
	check(-EPROTO, 1);
	raw[8] = 0x80000002;
	check(-EPROTO, 1);
	puts("PASS owner, matching, lock, single read, faults, 65538 TASK_STA values");
}
