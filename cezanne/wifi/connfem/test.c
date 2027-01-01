// SPDX-License-Identifier: GPL-2.0-only
/* Host replay of the staged init, remove and exit paths. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#define __init
#define __exit
#define KERNEL_VERSION(a, b, c) (((a) << 16) | ((b) << 8) | (c))
#define LINUX_VERSION_CODE KERNEL_VERSION(6, 18, 39)
#define CONNFEM_DEV_NUM 1
#define CONNFEM_DRIVER_NAME "connfem"
#define THIS_MODULE (&owner)
#define MAJOR(id) (id)
#define PTR_ERR(p) ((intptr_t)(p))
#define IS_ERR(p) ((uintptr_t)(p) >= (uintptr_t)-4095)
#define pr_info(...) quiet(__VA_ARGS__)
#define pr_err(...) quiet(__VA_ARGS__)
#define connfem_dev_read NULL
#define connfem_dev_unlocked_ioctl NULL
#define of_match_ptr(p) (p)
#define of_match_device(ids, ptr) ((ptr) == &pdev_mock.dev)

struct platform_device { int dev; const char *name; };
struct device_node { int unused; };
struct cdev { void *owner; };
struct file_operations { void *owner, *read, *unlocked_ioctl; };
struct connfem_context_ops {
	int (*get_available)(void *, bool *);
	void (*free)(void *);
};
static void connfem_plat_remove(struct platform_device *);
static struct platform_device pdev_mock;
static struct device_node node;
static int owner, connfem_of_ids[1], connfem_plat_drv;
static const char *config_file = "connfem.cfg";
static void *connfem_ctx;
static unsigned int connfem_major;
static int depth, fail_at, frees, firmware, references;
static bool match, bound;
enum stage { DRIVER = 1, REGION, CLASS, CDEV, DEVICE };
static const int failure[] = { 0, -EBUSY, -ENOSPC, -EEXIST, -ENOMEM, -EIO };
static void quiet(const char *fmt, ...) { }

static int acquire(int stage)
{
	assert(depth + 1 == stage);
	if (fail_at == stage)
		return failure[stage];
	depth++;
	return 0;
}

static void release(int stage)
{
	assert(depth == stage);
	depth--;
}

static struct device_node *of_find_matching_node(void *start, int *ids)
{
	assert(!start && ids == connfem_of_ids && !depth);
	if (!match)
		return NULL;
	references++;
	return &node;
}

static void of_node_put(struct device_node *np)
{
	assert(np == &node && references == 1);
	references--;
}

static int available(void *ctx, bool *ok)
{
	assert(ctx == connfem_ctx);
	*ok = true;
	return 0;
}

static void free_context(void *ctx)
{
	assert(ctx && ctx == connfem_ctx && !frees && depth <= DRIVER);
	frees++;
}

static bool connfem_is_internal(void)
{
	firmware++;
	return false;
}

static void cfm_cfg_process(const char *name)
{
	static struct connfem_context_ops ops = { available, free_context };

	assert(name == config_file && !connfem_ctx);
	firmware++;
	connfem_ctx = &ops;
}

static void platform_driver_unregister(int *driver)
{
	assert(driver == &connfem_plat_drv);
	if (bound)
		connfem_plat_remove(&pdev_mock);
	release(DRIVER);
}

static int alloc_chrdev_region(dev_t *id, int first, int count, const char *name)
{
	assert(first == 0 && count == 1 && !strcmp(name, "connfem"));
	*id = 247;
	return acquire(REGION);
}

static void *create(int stage)
{
	int ret = acquire(stage);

	return ret ? (void *)(intptr_t)ret : &owner;
}

static void cdev_init(struct cdev *dev, const struct file_operations *ops)
{
	assert(ops->owner == THIS_MODULE && depth == CLASS);
	dev->owner = NULL;
}

#define platform_driver_register(driver) acquire(DRIVER)
#define unregister_chrdev_region(id, count) release(REGION)
#define class_create(name) create(CLASS)
#define class_destroy(cls) do { assert((void *)(cls) == &owner); release(CLASS); } while (0)
#define cdev_add(dev, id, count) (assert((dev)->owner == THIS_MODULE), acquire(CDEV))
#define cdev_del(dev) release(CDEV)
#define device_create(cls, parent, id, data, name) create(DEVICE)
#define device_destroy(cls, id) release(DEVICE)
#include "init.inc"

int main(void)
{
	assert(registration_only == EXPECT_REGISTRATION_ONLY);
	registration_only = true;
	match = true;
	assert(connfem_mod_init() == -EOPNOTSUPP);
	assert(!references && !depth && !firmware && !connfem_ctx);
	match = false;

	/* No configuration, file alone, file with a bound platform device. */
	for (int mode = 0; mode < 3; mode++) {
		registration_only = mode == 0;
		bound = mode == 2;
		for (fail_at = DEVICE; fail_at >= 0; fail_at--) {
			frees = firmware = 0;
			assert(connfem_mod_init() == failure[fail_at]);
			if (!fail_at) {
				assert(depth == DEVICE && connfem_major == 247);
				assert(connfem_cdev_ctx.cfm == connfem_ctx);
				connfem_mod_exit();
			}
			assert(!depth && !references && !connfem_ctx);
			assert(!connfem_cdev_ctx.cfm);
			assert(frees == !!mode && firmware == 2 * !!mode);
		}
	}
	puts("PASS ConnFEM DT refusal, 15 init faults and 3 unloads");
}
