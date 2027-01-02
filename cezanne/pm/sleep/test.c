// SPDX-License-Identifier: GPL-2.0-only
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <errno.h>
#include <string.h>
#include <stdarg.h>

typedef unsigned long long u64;
typedef long long s64;
typedef uint32_t u32;
typedef int suspend_state_t;
#define __force
#include "events.h"

#define U32_MAX UINT32_MAX
#define U64_MAX UINT64_MAX
#define DEFINE_RAW_SPINLOCK(x) int x
#define raw_spin_lock_irqsave(lock,flags) do { assert(!(*(lock))++); flags = 1; } while (0)
#define raw_spin_unlock_irqrestore(lock,flags) do { assert((flags) && !--(*(lock))); } while (0)
#define MODULE_DESCRIPTION(...)
#define MODULE_LICENSE(...)
#define MODULE_PARM_DESC(...)
#define module_init(...)
#define module_exit(...)
#define module_param_cb(...)
#define __init
#define __exit
#define NOTIFY_DONE 0
#define TK_OFFS_BOOT 2
#define PAGE_SIZE 4096

struct kernel_param;
struct kernel_param_ops {
	int (*set)(const char *, const struct kernel_param *);
	int (*get)(char *, const struct kernel_param *);
};
struct notifier_block {
	int (*notifier_call)(struct notifier_block *, unsigned long, void *);
};

static int __attribute__((format(printf, 3, 4))) sysfs_emit_at(char *s, int at, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	int n = vsnprintf(s + at, PAGE_SIZE - at, fmt, ap);
	va_end(ap);
	assert(n > 0 && at + n < PAGE_SIZE);
	return n;
}
#define sysfs_emit(s, ...) sysfs_emit_at(s, 0, __VA_ARGS__)

static s64 mono, extra;
static bool atomic_trace;
static s64 ktime_mono_to_any(s64 t, int kind)
{
	assert(!atomic_trace && !t && kind == TK_OFFS_BOOT);
	return extra;
}
#define ktime_to_ns(t) (t)
static s64 ktime_get(void)
{
	assert(!atomic_trace);
	return mono;
}

static int board, fail, syncs;
static struct notifier_block *pm;
static void (*trace)(void *,const char *, int, bool);
static bool of_machine_is_compatible(const char *s)
{
	if (!strcmp(s, "xiaomi,cezanne"))
		return board & 1;
	assert(!strcmp(s, "mediatek,mt6885"));
	return board & 2;
}
static int register_trace_suspend_resume(typeof(trace) cb, void *arg)
{
	assert(!trace && !pm && !arg && !atomic_trace);
	if (fail == 1)
		return -ENOMEM;
	trace = cb;
	return 0;
}
static void unregister_trace_suspend_resume(typeof(trace) cb, void *arg)
{
	assert(cb == trace && !pm && !arg);
	trace = NULL;
}
static void tracepoint_synchronize_unregister(void)
{
	assert(!pm && !trace);
	syncs++;
}
static int register_pm_notifier(struct notifier_block *nb)
{
	assert(trace && !pm);
	if (fail == 2)
		return -EBUSY;
	pm = nb;
	return 0;
}
static void unregister_pm_notifier(struct notifier_block *nb)
{
	assert(trace && nb == pm);
	pm = NULL;
}
#include "driver.inc"

/* Run the original 4.14 report with ideal paired clock samples. */
struct kobject;
struct kobj_attribute;
struct timespec64 { s64 tv_sec; unsigned long tv_nsec; };
static s64 last_monotime, curr_monotime, last_stime, curr_stime;
#define ktime_sub(a, b) ((a) - (b))
static struct timespec64 ktime_to_timespec64(s64 ns)
{
	assert(ns >= 0);
	return (struct timespec64){ ns / 1000000000, ns % 1000000000 };
}
static struct timespec64 timespec64_sub(struct timespec64 a, struct timespec64 b)
{
	return ktime_to_timespec64((a.tv_sec - b.tv_sec) * 1000000000 +
				   (s64)a.tv_nsec - (s64)b.tv_nsec);
}
#include "stock.inc"

static void check_stock(const struct j10_interval *r)
{
	char expected[128], got[128];

	last_monotime = start_ns;
	curr_monotime = mono;
	last_stime = last_monotime + start_offset;
	curr_stime = curr_monotime + extra;
	assert(last_suspend_time_show(NULL, NULL, expected) > 0);
	snprintf(got, sizeof(got), "%llu.%09llu %llu.%09llu\n",
		 r->active_ns / 1000000000, r->active_ns % 1000000000,
		 r->sleep_ns / 1000000000, r->sleep_ns % 1000000000);
	assert(!strcmp(got, expected));
}

static void signal_pm(int event, s64 n, s64 off)
{
	mono = n;
	extra = off;
	assert(pm->notifier_call(pm, event, NULL) == NOTIFY_DONE);
	assert(!j10_lock);
}

static void mark(const char *what, int val, bool begin)
{
	atomic_trace = true;
	trace(NULL, what, val, begin);
	atomic_trace = false;
	assert(!j10_lock);
}

static void begin(int mode)
{
	mark("suspend_enter", mode, true);
	signal_pm(PM_SUSPEND_PREPARE, 20, 100);
	mark("freeze_processes", 0, true);
	mark("freeze_processes", 0, false);
	if (mode)
		mark("suspend_enter", mode, false);
}

static struct j10_interval finish(s64 ns)
{
	signal_pm(PM_POST_SUSPEND, 75, 100 + ns);
	assert(!logbook.tracking);
	return logbook.recent[(logbook.next + J10_RECORDS - 1) % J10_RECORDS];
}

static void machine(int mode)
{
	mark("machine_suspend", mode, true);
	mark("machine_suspend", mode, false);
}

static void check_history(void)
{
	char report[PAGE_SIZE], prefix[48];
	size_t len = j10_ops.get(report, NULL);
	assert(len == strlen(report) && len < PAGE_SIZE);
	char *p = report;
	for (unsigned int i = 0; i < logbook.used; ++i) {
		snprintf(prefix, sizeof(prefix), "\nseq=%llu ", logbook.pairs - i);
		p = strstr(p, prefix);
		assert(p);
		++p;
	}
	assert(!strstr(p, "\nseq="));
}

int main(void)
{
	for (; board < 3; ++board)
		assert(j10_start() == -ENODEV && !trace && !pm);
	fail = 1;
	assert(j10_start() == -ENOMEM && !syncs && !trace && !pm);
	fail = 2;
	assert(j10_start() == -EBUSY && syncs == 1 && !trace && !pm);
	fail = 0;
	assert(!j10_start() && trace && pm);
	check_history();
	assert(j10_ops.set("1", NULL) == -EPERM);

	machine(3);
	signal_pm(0x918, 0, 0);
	assert(!logbook.tracking && !logbook.pairs);
	signal_pm(PM_POST_SUSPEND, 1, 100);
	assert(logbook.unmatched == 1 && !logbook.pairs);
	signal_pm(PM_SUSPEND_PREPARE, 0, 100);
	begin(0);
	assert(logbook.lost == 1 && finish(0).phase == FREEZE);
	signal_pm(PM_SUSPEND_PREPARE, 0, 100);
	assert(finish(0).phase == START);

	const char *stages[] = { "dpm_prepare", "dpm_suspend", "dpm_suspend_late",
				 "dpm_suspend_noirq" };
	for (unsigned int stop = 0; stop <= 4; ++stop) {
		begin(3);
		mark("suspend_enter", 1, true); /* rejected concurrent requester */
		mark("dpm_suspend_noirq", 0, true);
		for (unsigned int i = 0; i < stop; ++i) {
			mark(stages[i], PM_EVENT_SUSPEND, true);
			mark(stages[i], PM_EVENT_SUSPEND, false);
		}
		struct j10_interval r = finish(0);
		assert(r.phase == DEVICES + stop && r.target == 3 && r.result == EARLY);
	}
	assert(logbook.counts[EARLY] == 7);
	u64 total = 0;
	for (int mode = PM_SUSPEND_TO_IDLE; mode <= PM_SUSPEND_MEM; ++mode) {
		for (int repeat = 1; repeat <= 8; ++repeat) {
			for (int i = 0; i < 512; ++i) {
				s64 ns = i < 2 ? i : (s64)i * 1000000000;
				begin(mode);
				for (int k = 0; k < repeat; ++k)
					machine(mode);
				mark("dpm_resume", PM_EVENT_SUSPEND, true);
				struct j10_interval r = finish(ns);
				check_stock(&r);
				total += ns;
				assert(r.stop_ns == 75 && r.active_ns == 55 && r.sleep_ns == (u64)ns);
				assert(r.target == mode && r.phase == MACHINE && r.entries == (u32)repeat);
				assert(r.result == (i ? TIMED : ZERO) && total == logbook.total_ns);
			}
			check_history();
		}
	}
	assert(logbook.used == J10_RECORDS && logbook.counts[TIMED] == 12264 &&
	       logbook.counts[ZERO] == 24);
	printf("PASS 12288 intervals vs 4.14 last_suspend_time, three targets, 1-8 machine cycles, 7 early returns\n");

	begin(3);
	assert(finish(1).result == INVALID);
	begin(3);
	machine(1);
	assert(finish(25).result == INVALID);
	begin(3);
	mark("machine_suspend", 3, true);
	assert(finish(25).result == INVALID);
	begin(1);
	mark("machine_suspend", 1, false);
	assert(finish(25).result == INVALID);
	begin(2);
	mark("machine_suspend", 2, true);
	machine(2);
	assert(finish(25).result == INVALID);
	begin(-1);
	machine(4);
	assert(finish(25).result == INVALID);
	begin(3);
	machine(3);
	assert(finish(-1).result == INVALID);
	signal_pm(PM_SUSPEND_PREPARE, 100, 100);
	machine(3);
	assert(finish(10).result == INVALID);
	signal_pm(PM_SUSPEND_PREPARE, INT64_MIN, INT64_MIN);
	machine(2);
	assert(finish(100).result == INVALID);
	assert(logbook.total_ns == total && logbook.counts[INVALID] == 9);
	logbook.total_ns = U64_MAX - 1;
	begin(3);
	machine(3);
	assert(finish(1).result == TIMED);
	begin(3);
	machine(3);
	assert(finish(1).result == INVALID && logbook.total_ns == U64_MAX);
	check_history();
	j10_stop();
	assert(!pm && !trace && syncs == 2);
	puts("PASS clocks, malformed events, saturation, history, permissions, rollback and exit");
	return 0;
}
