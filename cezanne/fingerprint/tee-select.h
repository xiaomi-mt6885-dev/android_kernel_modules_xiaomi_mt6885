/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * J10's original gf_spi_tee.c chooses the Goodix TA only after reading
 * its G6 device ID. Never change an already selected or in-use route.
 */
#include <linux/module.h>
#include <linux/mutex.h>

static DEFINE_MUTEX(j10_route_lock);
static bool j10_goodix_selected;
static bool j10_route_used;

int j10_teei_goodix_detected(void)
{
	guard(mutex)(&j10_route_lock);
	if (j10_goodix_selected)
		return 0;
	if (j10_route_used)
		return -EBUSY;

	/* The remaining twelve bytes match the original J10 Goodix UUID. */
	uuid_fp.timeLow = 0x8888c03f;
	j10_goodix_selected = true;
	return 0;
}
EXPORT_SYMBOL_GPL(j10_teei_goodix_detected);

struct TEEC_UUID *j10_teei_fp_uuid(void)
{
	guard(mutex)(&j10_route_lock);
	j10_route_used = true;
	return &uuid_fp;
}
