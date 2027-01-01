// SPDX-License-Identifier: GPL-2.0-only
/* Exercise the staged driver's actual WMT FEM command with a mock transport. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "connfem_api.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define U8_MAX UINT8_MAX
#define TRUE true
#define FALSE false
#define BTMTK_INFO(...) ((void)0)
#define BTMTK_ERR(...) ((void)0)
#define BTMTK_INFO_RAW(...) ((void)0)
#define WMT_EVT_INVALID 2
#define WMT_OPCODE_ANT_EFEM 0x55
#define BTMTK_TX_WAIT_VND_EVT 3

struct bt_internal_cmd {
	uint8_t waiting_event, wmt_opcode, result;
	uint16_t pending_cmd_opcode;
};

static struct btmtk_btif_dev {
	struct bt_internal_cmd internal_cmd;
	bool internal_cmd_sem, event_intercept;
} dev;
static struct btmtk_dev {
	struct btmtk_btif_dev *cif_dev;
} bt = { &dev }, *g_sbdev = &bt;

static struct connfem_epaelna_fem_info fem = {
	.id = 0x11223344, .part[CONNFEM_PORT_BT] = { 0x11, 0x22 },
};
static struct connfem_epaelna_pin_info pins;
static struct connfem_epaelna_flags_bt flags;
static int fem_ret, pin_ret, flags_ret, tx_ret, event_result;
static unsigned int gets, sends, allocs, frees;
static bool fail_alloc;
static uint8_t packet[260];
static size_t length;

int connfem_epaelna_get_fem_info(struct connfem_epaelna_fem_info *out)
{
	assert(++gets == 1);
	if (!fem_ret)
		*out = fem;
	return fem_ret;
}

int connfem_epaelna_get_pin_info(struct connfem_epaelna_pin_info *out)
{
	assert(++gets == 2);
	if (!pin_ret)
		*out = pins;
	return pin_ret;
}

int connfem_epaelna_get_flags(enum connfem_subsys subsys, void *out)
{
	assert(++gets == 3 && subsys == CONNFEM_SUBSYS_BT);
	if (!flags_ret)
		memcpy(out, &flags, sizeof(flags));
	return flags_ret;
}

static void *vmalloc(size_t size)
{
	assert(gets == 3);
	if (fail_alloc)
		return NULL;
	++allocs;
	return malloc(size);
}

static void vfree(void *p)
{
	++frees;
	free(p);
}

static void down(bool *locked)
{
	assert(!*locked);
	*locked = true;
}

static void up(bool *locked)
{
	assert(*locked && !dev.event_intercept);
	*locked = false;
	/* A second command can replace the result immediately after unlock. */
	dev.internal_cmd.result = 0xff;
}

static int btmtk_main_send_cmd(struct btmtk_dev *bdev, const uint8_t *cmd,
		uint32_t len, const uint8_t *evt, int n, int delay, int retry, int type)
{
	assert(bdev == &bt && dev.internal_cmd_sem && dev.event_intercept);
	assert(dev.internal_cmd.result == WMT_EVT_INVALID);
	assert(dev.internal_cmd.waiting_event == 0xe4);
	assert(dev.internal_cmd.pending_cmd_opcode == 0xfc6f);
	assert(dev.internal_cmd.wmt_opcode == 0x55);
	assert(!evt && !n && !delay && !retry && type == BTMTK_TX_WAIT_VND_EVT);
	assert(len <= sizeof(packet));
	length = len;
	memcpy(packet, cmd, len);
	sends++;
	dev.internal_cmd.result = event_result;
	return tx_ret;
}

#include "command.inc"

static void check(int result, unsigned int reads, unsigned int sent)
{
	gets = sends = allocs = frees = 0;
	assert(btmtk_intcmd_send_connfem_cmd() == result);
	assert(gets == reads && sends == sent && allocs == sent && frees == sent);
	assert(!dev.internal_cmd_sem && !dev.event_intercept);
}

int main(void)
{
	const uint8_t sample[] = {
		0x01, 0x6f, 0xfc, 19, 1, 0x55, 15, 0, 1,
		0x44, 0x33, 0x22, 0x11, 2, 4, 6, 1, 7, 8, 0, 3, 0x11, 0x22,
	};

	fem_ret = -EOPNOTSUPP;
	check(0, 1, 0);
	fem_ret = -EIO;
	check(-EIO, 1, 0);
	fem_ret = 0;
	fem.part[CONNFEM_PORT_BT] = (struct connfem_part){ 0 };
	check(0, 1, 0);
	fem.part[CONNFEM_PORT_BT] = (struct connfem_part){ 0x11, 0x22 };
	pin_ret = -EOPNOTSUPP;
	check(-EOPNOTSUPP, 2, 0);
	pin_ret = 0;
	pins.count = ARRAY_SIZE(pins.pin) + 1;
	check(-EINVAL, 2, 0);
	pins.count = 0;
	flags_ret = -EINVAL;
	check(-EINVAL, 3, 0);
	flags_ret = 0;
	fail_alloc = true;
	check(-ENOMEM, 3, 0);
	fail_alloc = false;
	check(0, 3, 1);
	assert(length == 17 && !packet[13] && !packet[14]);
	flags.elna = true;
	check(0, 3, 1);
	assert(packet[14] == 1);
	flags.epa = true;
	check(0, 3, 1);
	assert(packet[14] == 2);
	flags.epa_elna = true;
	pins = (struct connfem_epaelna_pin_info){ 2, { {4, 6, true}, {7, 8, false} } };
	check(0, 3, 1);
	assert(length == sizeof(sample) && !memcmp(sample, packet, length));
	pins.count = ARRAY_SIZE(pins.pin);
	check(0, 3, 1);
	assert(length == 17 + 3 * pins.count && packet[13] == pins.count);
	assert(packet[3] == length - 4 && packet[6] == length - 8);
	tx_ret = -ETIMEDOUT;
	check(-ETIMEDOUT, 3, 1);
	tx_ret = 0;
	event_result = 1;
	check(1, 3, 1);
	puts("Bluetooth FEM: missing data, bounds, command bytes, cleanup and result handoff passed");
	return 0;
}
