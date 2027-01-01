// SPDX-License-Identifier: GPL-2.0-only
/* Replay v010 resource acquisition on the host with each step failing in turn. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <sys/types.h>

#define GPS_DATA_LINK_NUM 2
#define GPS_DATA_LINK_DEV_NAME "gps_data_link_cdev"
#define MAJOR(n) ((n) >> 8)
#define smp_store_release(dst, val) (*(dst) = (val))

struct gps_each_device { dev_t devno; };
static struct gps_each_device devices[GPS_DATA_LINK_NUM];
static int gps_dl_devno_minor, gps_dl_devno_major;
static bool gps_dl_links_ready;
static int fail_at, depth, published;
enum step { MEMORY, LINKS, THREAD, IRQS, CHRDEV, L1, L5, DONE };

static int acquire(int step)
{
	assert(!gps_dl_links_ready && step == depth);
	if (fail_at == step)
		return -ENOMEM;
	depth++;
	return 0;
}

static void release(int step)
{
	assert(!gps_dl_links_ready && --depth == step);
}

static void gps_dl_reserved_mem_init(void) { acquire(MEMORY); }
static bool gps_dl_reserved_mem_is_ready(void) { return depth > MEMORY; }
static void gps_dl_reserved_mem_deinit(void) { release(MEMORY); }
static int gps_dl_ctx_links_init(void) { return acquire(LINKS); }
static void gps_dl_ctx_links_deinit(void) { release(LINKS); }
static int gps_dl_ctrld_init(void) { return acquire(THREAD); }
static void gps_dl_ctrld_deinit(void) { release(THREAD); }
static int gps_dl_irq_init(void) { return acquire(IRQS); }
static void gps_dl_irq_deinit(void) { release(IRQS); }

static int alloc_chrdev_region(dev_t *base, int minor, int n, const char *name)
{
	assert(!minor && n == 2 && name);
	*base = 0x100;
	return acquire(CHRDEV);
}
static void unregister_chrdev_region(dev_t base, int n)
{
	assert(base == 0x100 && n == 2);
	release(CHRDEV);
}
static struct gps_each_device *gps_dl_device_get(int n)
{
	assert(n == 0 || n == 1);
	return &devices[n];
}
static int gps_dl_cdev_setup(struct gps_each_device *dev, int n)
{
	assert(dev == &devices[n] && dev->devno == 0x100u + n);
	return acquire(L1 + n);
}
static void gps_dl_cdev_cleanup(struct gps_each_device *dev, int n)
{
	assert(dev == &devices[n]);
	release(L1 + n);
}
static void gps_dl_update_status_for_md_blanking(bool on)
{
	assert(!on && depth == DONE && !gps_dl_links_ready);
	published++;
}
static void gps_dl_register_conninfra_reset_cb(void) { published++; }
static void gps_dl_procfs_setup(void) { published++; }
#include "context-init.h"

int main(void)
{
	for (fail_at = MEMORY; fail_at < DONE; fail_at++) {
		assert(gps_dl_device_context_init() == -ENOMEM);
		assert(!depth && !gps_dl_links_ready && !published);
	}
	assert(!gps_dl_device_context_init());
	assert(depth == DONE && gps_dl_links_ready && published == 3);
	puts("PASS GPS context initialization and rollback at all seven stages");
	return 0;
}
