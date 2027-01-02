// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <sys/ioctl.h>
#include <stddef.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "modes.h"
#include "api.h"
typedef uint8_t u8;
typedef uint16_t u16;
typedef int irqreturn_t;
enum { IRQ_HANDLED = 1, MT_TOOL_FINGER, ABS_MT_POSITION_X, ABS_MT_POSITION_Y,
       ABS_MT_TOUCH_MAJOR, ABS_MT_WIDTH_MAJOR };
struct input_dev { int edges, key, width, reports, sync; };
struct i2c_client { int count, result; unsigned char packet[7]; };
struct work_struct;
#define DEFINE_MUTEX(name) bool name
#define EXPORT_SYMBOL_GPL(sym)
#define BIT(x) (1U << (x))
#define min_t(t, x, y) ((t)(x) < (t)(y) ? (t)(x) : (t)(y))
#define dev_warn_ratelimited(...) ((void)0)
static void mutex_lock(bool *locked) { assert(!*locked); *locked = true; }
static void mutex_unlock(bool *locked) { assert(*locked); *locked = false; }
static u16 get_unaligned_be16(const u8 *p) { return p[0] * 256 + p[1]; }
static void input_report_key(struct input_dev *in, int code, bool state)
{
	assert(code == 0x152 && state != in->key);
	in->key = state;
	in->edges++;
}
static void input_sync(struct input_dev *in) { in->sync++; }
#define input_mt_slot(in, slot) assert((slot) < 10)
#define input_mt_report_slot_state(in, tool, state) ((in)->reports++)
#define input_mt_sync_frame(in) ((void)0)
static void input_report_abs(struct input_dev *in, int axis, int val)
{
	if (axis == ABS_MT_WIDTH_MAJOR)
		in->width = val;
}
static int i2c_master_send(struct i2c_client *c, const unsigned char *packet, int len)
{
	assert(len == 7);
	c->count++;
	memcpy(c->packet, packet, len);
	return c->result;
}
static u8 frame[91];
static int fail_at, acks;
static int ts_read(struct i2c_client *c, u16 reg, u8 *out, u16 len)
{
	int offset = reg - 0x4180;
	assert(offset >= 0 && offset + len <= (int)sizeof(frame));
	if (reg == fail_at)
		return -EIO;
	memcpy(out, frame + offset, len);
	return 0;
}
static int ts_ack(struct i2c_client *c) { acks++; return 0; }
#include "actual.inc"

#define __user
#define container_of(p, type, member) ((type *)((char *)(p) - offsetof(type, member)))
struct kref { int count; };
struct miscdevice { int dummy; };
struct inode;
struct file { void *private_data; };
static int freed;
#define kfree(p) do { assert(p); ++freed; } while (0)
#define kref_get(p) ((p)->count++)
#define kref_put(p, cb) do { assert((p)->count > 0); if (!--(p)->count) (cb)(p); } while (0)
static int user_error;
#define copy_from_user(dest, src, n) (user_error == 1 ? 1 : (memcpy(dest, src, n), 0))
#define copy_to_user(dest, src, n) (user_error == 2 ? 1 : (memcpy(dest, src, n), 0))
#include "ioctl.inc"

/* Compile the original 4.14 encoder as the reference, with a capture-only bus. */
struct goodix_ts_device { int unused; };
static struct { struct goodix_ts_device *ts_dev; } core, *goodix_core_data = &core;
static struct { int touch_mode[20][6]; } xiaomi_touch_interfaces;
#define atomic_read(p) 0
#define TP_SLEEP 1
#define ts_info(...) ((void)0)
#define ts_err(...) assert(false)
static u8 expected[7];
static int goodix_i2c_write(struct goodix_ts_device *d, int addr, const u8 *p, int len)
{
	assert(len == 5);
	expected[0] = addr >> 8;
	expected[1] = addr;
	memcpy(expected + 2, p, 5);
	return 0;
}
#include "stock.inc"
_Static_assert(VALUE_TYPE_SIZE == 6 && Touch_Mode_NUM == 20, "4.14 ioctl payload");
static void checksum(u8 *p, int n)
{
	unsigned int sum = 0;
	for (int i = 0; i < n; i++)
		sum += p[i];
	p[n] = sum >> 8;
	p[n + 1] = sum;
}
static void make_frame(int n, int status)
{
	memset(frame, 0, sizeof(frame));
	frame[0] = status;
	frame[2] = n;
	checksum(frame, 6);
	for (int i = 0; i < n; i++) {
		frame[8 + i * 8] = i << 4;
		frame[8 + i * 8 + 3] = 70;
	}
	checksum(frame + 8, n * 8);
	frame[10 + n * 8] = 218;
}
static int request(int cmd, int mode, int value)
{
	int words[6] = {mode, value};
	int ret = j10_gt9896_feature(cmd, words);
	assert(!feature_lock);
	return ret ? ret : words[0];
}
int main(void)
{
	struct i2c_client bus = { .result = 7 };
	struct input_dev in = {};
	struct cez_touch ts = { .input = &in, .client = &bus };
	int modes[] = { Touch_Game_Mode, Touch_UP_THRESHOLD, Touch_Tolerance,
			Touch_Edge_Filter, Touch_Panel_Orientation };
	int words[6] = {Touch_Edge_Filter, 0, 0, 0, 12, 34};
	assert(request(GET_CUR_VALUE, 0, 0) == -ENODEV);
	j10_defaults(&ts.modes);
	online = &ts;
	assert(!j10_gt9896_feature(GET_MODE_VALUE, words));
	assert(!memcmp(words, (int[]){2, 2, 0, 3, 12, 34}, sizeof(words)));
	for (int n = 0; n < 512; n++) {
		int bits = n;
		for (int i = 0; i < 5; i++) {
			int val = bits & (i == 0 ? 1 : 3);
			bits >>= i == 0 ? 1 : 2;
			xiaomi_touch_interfaces.touch_mode[modes[i]][SET_CUR_VALUE] = val;
			assert(!request(SET_CUR_VALUE, modes[i], val));
			assert(request(GET_CUR_VALUE, modes[i], 0) == val);
		}
		gtp_set_cur_value_work(NULL);
		assert(!memcmp(bus.packet, expected, sizeof(expected)));
	}
	assert(request(GET_MIN_VALUE, Touch_Game_Mode, 0) == 0);
	assert(request(GET_MAX_VALUE, Touch_Game_Mode, 0) == 1);
	assert(request(GET_DEF_VALUE, Touch_Edge_Filter, 0) == 2);
	assert(!request(RESET_MODE, 0, 0));
	assert(request(GET_CUR_VALUE, Touch_Panel_Orientation, 0) == 3);
	assert(!request(SET_CUR_VALUE, Touch_Edge_Filter, INT_MAX));
	assert(request(GET_CUR_VALUE, Touch_Edge_Filter, 0) == 3);
	assert(!request(RESET_MODE, Touch_Edge_Filter, 0));
	for (int ret = -1; ret <= 6; ret++) {
		bus.result = ret < 0 ? -ETIMEDOUT : ret;
		assert(request(SET_CUR_VALUE, Touch_Edge_Filter, 1) ==
		       (ret < 0 ? -ETIMEDOUT : -EIO));
		assert(request(GET_CUR_VALUE, Touch_Edge_Filter, 0) == 2);
	}
	int sent = bus.count;
	assert(request(SET_CUR_VALUE, -1, 0) == -EINVAL);
	assert(request(SET_CUR_VALUE, INT_MAX, 0) == -EINVAL);
	assert(request(SET_CUR_VALUE, Touch_Aod_Enable, 1) == -EOPNOTSUPP);
	assert(request(SET_CUR_VALUE, Touch_Fod_Enable, -2) == -ERANGE);
	assert(request(SET_CUR_VALUE, Touch_Fod_Enable, 101) == -ERANGE);
	assert(request(7, 0, 0) == -ENOTTY);
	for (int status = 0; status < 256; status++)
		for (int mode = -1; mode <= 100; mode++)
			assert(j10_fod_down(mode, status, 1) ==
			       ((status & 0x88) == 0x88 && mode > 0 && mode != 100));
	make_frame(1, 0x88);
	ts_irq(0, &ts);
	assert(!in.key && !in.width);
	assert(!request(SET_CUR_VALUE, Touch_Fod_Enable, 1));
	for (int n = 1; n <= 10; n++) {
		make_frame(n, 0x88);
		in.reports = 0;
		ts_irq(0, &ts);
		assert(in.reports == n && in.key && in.width == 218 && in.edges == 1);
	}
	assert(!request(SET_CUR_VALUE, Touch_Fod_Enable, 100));
	assert(in.edges == 2 && !in.key && !in.width && !ts.fod_slots);
	assert(!request(SET_CUR_VALUE, Touch_Fod_Enable, 1));
	int sync = in.sync;
	for (int i = 0; i < 7; i++) {
		make_frame(2, 0x88);
		fail_at = 0;
		switch (i) {
		case 0: frame[0] ^= 8; break;
		case 1: frame[8] ^= 1; break;
		case 2: frame[16] = 0; checksum(frame + 8, 16); break;
		case 3: frame[10] = 10; checksum(frame + 8, 16); break;
		case 4: frame[2] = 11; checksum(frame, 6); break;
		case 5: fail_at = 0x4180; break;
		case 6: fail_at = 0x4180 + 19; break;
		}
		ts_irq(0, &ts);
		assert(!in.key && in.sync == sync && !feature_lock);
	}
	fail_at = 0;
	make_frame(1, 0x88);
	ts_irq(0, &ts);
	make_frame(0, 0x88);
	ts_irq(0, &ts);
	assert(!in.key && in.edges == 4);
	make_frame(2, 0x88);
	ts_irq(0, &ts);
	struct j10_touch touch = { .ref = { 1 } };
	struct file fp = { .private_data = &touch.misc };
	assert(!feature_open(NULL, &fp) && fp.private_data == &touch && touch.ref.count == 2);
	unsigned long arg = (unsigned long)words;
	words[0] = Touch_Edge_Filter;
	assert(feature_ioctl(&fp, 7, arg) == -ENOTTY);
	for (user_error = 1; user_error <= 2; user_error++)
		assert(feature_ioctl(&fp, GET_CUR_VALUE, arg) == -EFAULT);
	user_error = 0;
	assert(!feature_ioctl(&fp, _IOWR('T', GET_MODE_VALUE, int[6]), arg));
	assert(!memcmp(words, (int[]){2, 2, 0, 3, 12, 34}, sizeof(words)));
	feature_detach(&touch);
	assert(touch.gone && !touch.lock && !ts.fod_slots && !in.width && !in.key);
	kref_put(&touch.ref, drop_ref);
	assert(!freed && feature_ioctl(&fp, GET_CUR_VALUE, arg) == -ENODEV);
	assert(!feature_close(NULL, &fp) && freed == 1);
	assert(!request(SET_CUR_VALUE, Touch_Fod_Enable, 1));
	ts_irq(0, &ts);
	assert(in.key && in.width && ts.fod_slots == 3);
	offline(&ts);
	assert(!in.key && in.edges == 8 && !feature_lock && !in.width);
	assert(request(SET_CUR_VALUE, 0, 1) == -ENODEV && sent == bus.count);
	puts("PASS GT9896 512 stock packets, 26112 FOD gates, 1-10 contacts, 7 invalid frames, 8 write failures, ioctl faults, release, open file detach and IRQ teardown");
}
