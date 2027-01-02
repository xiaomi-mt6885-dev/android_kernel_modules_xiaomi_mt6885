/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int spinlock_t;
struct i2c_client { int addr; };
struct file { void *private_data; };
struct inode;
int stock_send(struct i2c_client *client, const char *data, unsigned int len);
void stock_delay(unsigned int us);
#define printk(...) ((void)0)
#define LOG_INF(...) ((void)0)
#define spin_lock(...) ((void)0)
#define spin_unlock(...) ((void)0)
#define udelay(us) stock_delay(us)
#define mdelay(ms) stock_delay((ms) * 1000)
#define i2c_master_send stock_send
