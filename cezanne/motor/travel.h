// SPDX-License-Identifier: GPL-2.0-only
/* Cezanne ti-drv8846 native and compat v2.0 layout. */
#ifndef J10_TRAVEL_H
#define J10_TRAVEL_H
enum motor_state { STILL = 10, SPEEDUP, SLOWDOWN, STOP };

struct motion {
	__u32 up, fast_ms, fast_ns, slow_ms, slow_ns;
};

struct motor64 {
	struct motion move;
	__u32 pad0;
	__s64 left_ms;
	__u32 state, pad1;
};

struct motor32 {
	struct motion move;
	__s32 left_ms;
	__u32 state;
};

#define SET_AUTO(t) _IOW('D', 104, struct t)
#define SET_MANUAL(t) _IOW('D', 105, struct t)
#define GET_TIME(t) _IOR('D', 119, struct t)
#define GET_STATE(t) _IOR('D', 120, struct t)

#define FAST_NS 54171U
#define SLOW_NS 625000U

/* No greater than the stock 4.14 drv8846 debug travel times.
 * Actual direction and endpoint calibration still need bench validation.
 */
static inline int plan(const struct motion *m, bool two_stage)
{
	unsigned int limit = m->up ? 604 : 606;

	if (m->up > 1 || !m->fast_ms || m->fast_ms > limit ||
	    m->fast_ns != FAST_NS)
		return -EINVAL;
	if (two_stage && (m->slow_ns != SLOW_NS || !m->slow_ms ||
			  m->slow_ms > limit - m->fast_ms))
		return -EINVAL;
	return 0;
}

static inline unsigned int pulses(unsigned int ms, bool fast)
{
	/* Round down. Never extend travel to the next whole pulse. */
	return ms * 1000000U / (fast ? FAST_NS : SLOW_NS);
}
#endif
