// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne system suspend accounting. No SPM access or sleep control. */
#include <linux/module.h>
#include <linux/of.h>
#include <linux/spinlock.h>
#include <linux/suspend.h>
#include <linux/sysfs.h>
#include <linux/timekeeping.h>
#include <trace/events/power.h>

enum j10_phase {
	START, FREEZE, DEVICES, PREPARE, SUSPEND, LATE, NOIRQ, MACHINE,
};

enum j10_result {
	EARLY, ZERO, TIMED, INVALID,
};

struct j10_interval {
	u64 number, stop_ns, active_ns, sleep_ns;
	u32 entries;
	enum j10_phase phase;
	enum j10_result result;
	int target;
};

#define J10_RECORDS 8
struct j10_log {
	struct j10_interval recent[J10_RECORDS];
	u64 pairs, lost, unmatched, counts[INVALID + 1], total_ns;
	unsigned int next, used;
	bool tracking;
};

static DEFINE_RAW_SPINLOCK(j10_lock);
static struct j10_log logbook;
static struct j10_interval pending;
static bool inside;
static s64 start_ns, start_offset;

/* The first suspend_enter trace precedes system_transition_mutex. Only
 * its ending event is inside a serialized PM notifier interval. Sampling
 * pm_suspend_target_state in PREPARE or POST would normally report ON.
 */
static void j10_trace(void *data, const char *action, int val, bool start)
{
	struct j10_interval *p = &pending;
	enum j10_phase phase;
	unsigned long flags;

	if (!strcmp(action, "machine_suspend"))
		phase = MACHINE;
	else if (!start && !strcmp(action, "suspend_enter"))
		phase = DEVICES;
	else if (start && !strcmp(action, "freeze_processes"))
		phase = FREEZE;
	else if (start && val == PM_EVENT_SUSPEND && !strcmp(action, "dpm_prepare"))
		phase = PREPARE;
	else if (start && val == PM_EVENT_SUSPEND && !strcmp(action, "dpm_suspend"))
		phase = SUSPEND;
	else if (start && val == PM_EVENT_SUSPEND && !strcmp(action, "dpm_suspend_late"))
		phase = LATE;
	else if (start && val == PM_EVENT_SUSPEND && !strcmp(action, "dpm_suspend_noirq"))
		phase = NOIRQ;
	else
		return;

	/* machine_suspend may run with local IRQs off and timekeeping frozen. */
	raw_spin_lock_irqsave(&j10_lock, flags);
	if (logbook.tracking) {
		if (phase > p->phase)
			p->phase = phase;
		if (phase == DEVICES || phase == MACHINE) {
			if (val < PM_SUSPEND_TO_IDLE || val > PM_SUSPEND_MEM ||
			    (p->target && val != p->target))
				p->result = INVALID;
			else
				p->target = val;
		}
		if (phase == MACHINE) {
			if (inside == start || p->entries == U32_MAX)
				p->result = INVALID;
			else if (!start)
				p->entries++;
			inside = start;
		}
	}
	raw_spin_unlock_irqrestore(&j10_lock, flags);
}

static void j10_finish(s64 now, s64 offset)
{
	struct j10_interval *p = &pending;
	struct j10_log *l = &logbook;

	p->number = ++l->pairs;
	if (inside || p->result == INVALID || start_ns < 0 || now < start_ns ||
	    start_offset < 0 || offset < start_offset) {
		p->result = INVALID;
	} else {
		p->stop_ns = now;
		p->active_ns = now - start_ns;
		p->sleep_ns = offset - start_offset;
		if (!p->entries)
			p->result = p->sleep_ns ? INVALID : EARLY;
		else if (!p->sleep_ns)
			p->result = ZERO;
		else if (p->sleep_ns > U64_MAX - l->total_ns)
			p->result = INVALID;
		else {
			p->result = TIMED;
			l->total_ns += p->sleep_ns;
		}
	}
	l->counts[p->result]++;
	l->recent[l->next] = *p;
	l->next = (l->next + 1) % J10_RECORDS;
	if (l->used < J10_RECORDS)
		l->used++;
	l->tracking = false;
}

static int j10_notice(struct notifier_block *nb, unsigned long event, void *data)
{
	s64 now, offset;
	unsigned long flags;

	if (event != PM_SUSPEND_PREPARE && event != PM_POST_SUSPEND)
		return NOTIFY_DONE;

	/* Use the boot offset directly. Two consecutive clock reads can
	 * otherwise turn a zero-duration abort into a tiny positive sleep.
	 */
	now = ktime_to_ns(ktime_get());
	offset = ktime_to_ns(ktime_mono_to_any(0, TK_OFFS_BOOT));
	raw_spin_lock_irqsave(&j10_lock, flags);
	if (event == PM_SUSPEND_PREPARE) {
		if (logbook.tracking)
			logbook.lost++;
		logbook.tracking = true;
		pending = (struct j10_interval){};
		inside = false;
		start_ns = now;
		start_offset = offset;
	} else if (logbook.tracking) {
		j10_finish(now, offset);
	} else {
		logbook.unmatched++;
	}
	raw_spin_unlock_irqrestore(&j10_lock, flags);
	return NOTIFY_DONE;
}

static struct notifier_block j10_pm = {
	.notifier_call = j10_notice,
};

static int j10_show(char *buf, const struct kernel_param *kp)
{
	static const char * const phases[] = {
		"notifier", "freeze", "devices", "prepare", "suspend", "late", "noirq", "machine",
	};
	static const char * const results[] = { "early", "zero", "timed", "invalid" };
	static const char * const modes[] = { "unknown", "s2idle", "standby", "mem" };
	struct j10_log copy;
	unsigned long flags;
	unsigned int i;
	int len;

	raw_spin_lock_irqsave(&j10_lock, flags);
	copy = logbook;
	raw_spin_unlock_irqrestore(&j10_lock, flags);

	len = sysfs_emit(buf, "pairs=%llu early=%llu zero=%llu timed=%llu invalid=%llu total_sleep_ns=%llu\n",
			 copy.pairs, copy.counts[EARLY], copy.counts[ZERO], copy.counts[TIMED],
			 copy.counts[INVALID], copy.total_ns);
	len += sysfs_emit_at(buf, len, "tracking=%u lost_prepare=%llu unmatched_post=%llu\n",
			     copy.tracking, copy.lost, copy.unmatched);
	for (i = 0; i < copy.used; ++i) {
		const struct j10_interval *r =
			&copy.recent[(copy.next + J10_RECORDS - 1 - i) % J10_RECORDS];

		len += sysfs_emit_at(buf, len, "seq=%llu target=%s reached=%s entries=%u result=%s "
				     "end_mono_ns=%llu active_ns=%llu sleep_ns=%llu\n",
				     r->number, modes[r->target], phases[r->phase], r->entries,
				     results[r->result], r->stop_ns, r->active_ns, r->sleep_ns);
	}
	return len;
}

static int j10_reject(const char *val, const struct kernel_param *kp)
{
	return -EPERM;
}

static const struct kernel_param_ops j10_ops = {
	.set = j10_reject, .get = j10_show,
};
module_param_cb(history, &j10_ops, NULL, 0400);
MODULE_PARM_DESC(history, "Cezanne system suspend phases and timekeeping deltas");

static void j10_drop_trace(void)
{
	unregister_trace_suspend_resume(j10_trace, NULL);
	tracepoint_synchronize_unregister();
}

static int __init j10_start(void)
{
	int ret;

	if (!of_machine_is_compatible("xiaomi,cezanne") ||
	    !of_machine_is_compatible("mediatek,mt6885"))
		return -ENODEV;
	ret = register_trace_suspend_resume(j10_trace, NULL);
	if (ret)
		return ret;
	ret = register_pm_notifier(&j10_pm);
	if (ret)
		j10_drop_trace();
	return ret;
}

static void __exit j10_stop(void)
{
	unregister_pm_notifier(&j10_pm);
	j10_drop_trace();
}
module_init(j10_start);
module_exit(j10_stop);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne read-only suspend history and timekeeping counters");
