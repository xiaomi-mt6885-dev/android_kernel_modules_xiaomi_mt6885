// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include "akm09970.h"

typedef uint8_t u8;
typedef int irqreturn_t, atomic_t, wait_queue_head_t, poll_table;
typedef unsigned int __poll_t;
struct cdev { int unused; };
struct device { void *arg; };
struct i2c_client { struct device dev; };
struct inode { struct cdev *i_cdev; };
struct file { void *private_data; };
struct gpio_desc { bool high; };
struct mutex { int locked; };
struct work_struct { bool queued; };
struct delayed_work { struct work_struct work; };
#define __user
#define IRQ_HANDLED 1
#define to_i2c_client(d) (d)
#define i2c_get_clientdata(d) ((d)->arg)
#define to_delayed_work(p) ((struct delayed_work *)(p))
#define container_of(p,t,m) ((t *)((char *)(p) - offsetof(t,m)))
#define READ_ONCE(p) (p)
#define WRITE_ONCE(p, v) ((p)=(v))
#define scoped_guard(t, x) if (1)
#define guard(t) (void)
#define mutex_lock(m) assert(!(m)->locked++)
#define mutex_unlock(m) assert(--(m)->locked == 0)
#define poll_wait(f, w, t) ((void)0)
#define atomic_set(x, v) (*(x) = (v))
#define wake_up_interruptible(w) (++*(w))
#define dev_warn_ratelimited(...) ((void)0)
#define dev_warn(...) ((void)0)
#define msecs_to_jiffies(x) (x)
#define usleep_range(x,y) ((void)0)
#define gpiod_set_raw_value_cansleep(g, x) ((g)->high=(x))
#define copy_from_user(dst, src, n) copy(dst, src, n)
#define copy_to_user(dst, src, n) copy(dst, src, n)
static int copy(void *d, const void *s, int n)
{
	if (!d || !s)
		return 1;
	memcpy(d, s, n);
	return 0;
}
static int atomic_xchg(int *p, int v)
{
	int prev = *p;

	*p = v;
	return prev;
}

static int enabled, freed, writes, fail_write, read_length, reg;
static u8 reply[8];
static struct gpio_desc rst;
static void enable_irq(int i) { assert(i == 42 && !enabled++ && !freed); }
static void disable_irq(int i) { assert(i == 42 && !--enabled); }
static void free_irq(int i, void *a) { assert(!freed++ && !enabled && !rst.high); }
static void schedule_delayed_work(struct delayed_work *d, int ms)
{
	assert(ms == 500 && !d->work.queued && enabled);
	d->work.queued = true;
}
static void cancel_delayed_work_sync(struct delayed_work *d)
{
	assert(!enabled);
	d->work.queued = false;
}
static int i2c_smbus_read_i2c_block_data(struct i2c_client *c, u8 r, u8 len, u8 *dst)
{
	assert(rst.high && !freed);
	assert((r == 0 && len == 2) || (r == 0x17 && len == 8 && enabled));
	if (read_length > 0) {
		assert(read_length <= len);
		memcpy(dst, reply, read_length);
	}
	return read_length;
}
static int i2c_smbus_write_byte_data(struct i2c_client *c, u8 r, u8 val)
{
	assert(rst.high && !enabled && !freed && r == 0x21);
	reg = val;
	++writes;
	return fail_write;
}

/* MODULE */

int main(void)
{
	struct i2c_client client;
	struct akm a = { .irq = 42, .reset = &rst, .client = &client, .hz = 100 };
	struct inode inode = { .i_cdev = &a.cdev };
	struct file f;
	struct akm09970_platform_data p = { .sensor_state = 1 };
	unsigned long arg = (unsigned long)&p;

	client.dev.arg = &a;
	assert(AKM_IOC_SET_ACTIVE == 0x400b4d6e && AKM_IOC_SET_MODE == 0x400b4d6f);
	assert(AKM_IOC_GET_SENSEDATA == 0x800b4d71 && AKM_IOC_GET_SENSSMR == 0x800b4d72);
	akm_reset(&a);
	read_length = -ENXIO;
	assert(akm_identify(&client) == -ENXIO);
	reply[0] = 0x48;
	read_length = 1;
	assert(akm_identify(&client) == -EIO);
	read_length = 2;
	assert(akm_identify(&client) == -ENODEV);
	reply[1] = 0xc0;
	assert(!akm_identify(&client));
	rst.high = false;
	for (int hz = 0; hz <= 255; ++hz)
		assert(akm_mode(hz) == ((hz < 20 || hz >= 100) ? 14 : hz >= 50 ? 12 : 10));
	assert(!akm_open(&inode, &f));
	assert(akm_ioctl(&f, AKM_IOC_SET_MODE, 0) == -EFAULT);
	assert(akm_ioctl(&f, AKM_IOC_GET_SENSEDATA, 0) == -EFAULT);
	assert(akm_ioctl(&f, 0x400c4d6e, arg) == -ENOTTY);
	fail_write = -EREMOTEIO;
	assert(akm_ioctl(&f, AKM_IOC_SET_ACTIVE, arg) == -EREMOTEIO);
	assert(!rst.high && !enabled && !a.running && !a.first.work.queued);
	fail_write = 0;
	assert(!akm_ioctl(&f, AKM_IOC_SET_ACTIVE, arg));
	assert(!akm_ioctl(&f, AKM_IOC_SET_ACTIVE, arg));
	assert(reg == 14 && writes == 2 && enabled && a.first.work.queued);
	p.sensor_mode = 50;
	assert(!akm_ioctl(&f, AKM_IOC_SET_MODE, arg) && reg == 14);
	assert(!akm_ioctl(&f, AKM_IOC_GET_SENSSMR, arg) && !p.sensor_smr);
	assert(!akm_ioctl(&f, AKM_IOC_GET_SENSEDATA, arg) && !p.data[0]);
	a.first.work.queued = false;
	akm_first(&a.first.work);
	assert(!a.valid && a.first.work.queued);
	read_length = 8;
	reply[0] = 1;
	reply[1] = 0;
	akm_irq(42, &a);
	assert(!akm_poll(&f, NULL));
	reply[0] = 0;
	reply[1] = 0x80;
	akm_irq(42, &a);
	assert(!akm_poll(&f, NULL));
	reply[1] = 1;
	reply[7] = 0xff;
	a.first.work.queued = false;
	akm_first(&a.first.work);
	assert(a.valid && !a.first.work.queued && akm_poll(&f, NULL) == (EPOLLIN|EPOLLRDNORM));
	assert(!akm_poll(&f, NULL));
	reply[7] = 0;
	read_length = 7;
	akm_irq(42, &a);
	assert(!akm_poll(&f, NULL));
	assert(!akm_ioctl(&f, AKM_IOC_GET_SENSEDATA, arg) && p.data[7] == 0xff);
	read_length = 8;
	akm_irq(42, &a);
	assert(akm_poll(&f, NULL));
	assert(!akm_suspend(&client.dev) && !enabled && !rst.high && !a.valid && !reg);
	assert(!akm_ioctl(&f, AKM_IOC_GET_SENSEDATA, arg) && !p.data[1]);
	assert(!akm_resume(&client.dev) && enabled && reg == 12 && a.first.work.queued);
	assert(!akm_close(&inode, &f) && !rst.high && !a.first.work.queued);
	assert(!akm_open(&inode, &f));
	p.sensor_state = 1;
	assert(!akm_ioctl(&f, AKM_IOC_SET_ACTIVE, arg));
	fail_write = -EIO;
	akm_detach(&a);
	assert(!a.first.work.queued && !enabled && !rst.high && freed && a.dead);
	assert(akm_ioctl(&f, AKM_IOC_SET_ACTIVE, arg) == -ENODEV);
	assert(akm_poll(&f, NULL) == (EPOLLHUP|EPOLLERR));
	assert(!akm_close(&inode, &f) && akm_open(&inode, &f) == -ENODEV);
	puts("AKM ioctl ABI, WIA, frequency, IRQ/poll, retry, error handling, PM and detach PASS");
}
