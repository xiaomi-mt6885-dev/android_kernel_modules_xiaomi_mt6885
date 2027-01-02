// SPDX-License-Identifier: GPL-2.0-only
/* Compile actual mux, delayed work, removal and OF publication logic with
 * a deterministic scheduler, a fault-injectable switch and a simulated OF.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include <string.h>
#include <assert.h>
#include <errno.h>

#define BIT(n) (1u << (n))
#define EPROBE_DEFER 517
#define dev_err(dev, fmt, ...) do { if (0) printf(fmt, ##__VA_ARGS__); } while (0)
#define container_of(p, t, member) ((t *)((char *)(p) - offsetof(t, member)))
#define typec_mux_get_drvdata(m) ((m)->data)
#define i2c_get_clientdata(m) ((m)->data)
#define to_delayed_work(w) container_of(w, struct delayed_work, work)
#define delayed_work_pending(w) ((w)->delay)
#define cancel_delayed_work(w) ((w)->delay = 0)
#define cancel_delayed_work_sync(w) cancel_delayed_work(w)
#define mod_delayed_work(q, w, t) ((w)->delay = (t))
#define msecs_to_jiffies(t) (t)
#define mutex_lock(m) do { assert(!(m)->held); (m)->held = true; } while (0)
#define mutex_unlock(m) do { assert((m)->held); (m)->held = false; } while (0)
#define usleep_range(min, max) assert((min) >= 50 && (max) >= (min))
#define TCPC_CC_STATE_SRC_OPEN 0
#define fallthrough __attribute__((fallthrough))
enum typec_cc_status { TYPEC_CC_OPEN, TYPEC_CC_RA, TYPEC_CC_RD, TYPEC_CC_RP_DEF,
		       TYPEC_CC_RP_1_5, TYPEC_CC_RP_3_0 };
enum { TYPEC_STATE_SAFE, TYPEC_STATE_USB, TYPEC_MODE_USB2, TYPEC_MODE_USB3,
       TYPEC_MODE_USB4, TYPEC_MODE_AUDIO, TYPEC_MODE_DEBUG };
enum { SW_HEADPHONE_INSERT, SW_MICROPHONE_INSERT };
struct typec_mux_state { unsigned int mode; bool alt; };
struct typec_mux_dev { void *data; };
struct mutex { bool held; };
struct work_struct { int id; };
struct delayed_work { struct work_struct work; unsigned int delay; };
struct regmap { unsigned int reg[32]; };
struct pinctrl_state { bool uart; };
struct pinctrl { bool uart; };
struct input_dev { unsigned int sync, mic_reset; bool hp; };

static int step, fail_at;
static unsigned int writes, pin_changes;
static bool stuck_usb;
static int fault(void)
{
	step++;
	return fail_at < 0 || fail_at == step;
}
static int regmap_write(struct regmap *m, int reg, unsigned int val)
{
	if (fault()) return -EIO;
	writes++;
	m->reg[reg] = val;
	/* ACKed USB enable normally moves the switch. Allow an ACK without
	 * a physical route change to exercise post-write verification.
	 */
	if (reg == 0x04 && val == 0x98 && !stuck_usb)
		m->reg[0x06] = (m->reg[0x06] & 0xf0) | 0x5;
	return 0;
}
static int regmap_read(struct regmap *m, int reg, unsigned int *val)
{
	if (fault()) return -EIO;
	*val = m->reg[reg];
	return 0;
}
#define regmap_set_bits(m, r, b) regmap_write(m, r, (m)->reg[r] | (b))
#define regmap_clear_bits(m, r, b) regmap_write(m, r, (m)->reg[r] & ~(b))
static int pinctrl_select_state(struct pinctrl *p, struct pinctrl_state *state)
{
	if (fault()) return -EIO;
	pin_changes++;
	p->uart = state->uart;
	return 0;
}
static void input_report_switch(struct input_dev *i, int code, bool on)
{
	if (code == SW_HEADPHONE_INSERT) {
		assert(on != i->hp);
		i->hp = on;
	} else {
		assert(!on && code == SW_MICROPHONE_INSERT);
		i->mic_reset++;
	}
}
#define input_sync(i) ((i)->sync++)

typedef uint32_t u32, __be32;
#define cpu_to_be32(n) __builtin_bswap32(n)
struct device_node { int refs; };
struct device { struct device_node *of_node; };
struct i2c_client { struct device dev; void *data; };
struct property { char *name; void *value; int length; };
enum { OK, MISSING, WRONG_LINK, NO_CLIENT, LOCKED, LIVE, SWITCH_PRESENT, ADD_FAILED };
static int scenario;
static struct device_node acc, node, connector_node, sw;
static struct i2c_client tc;
static int locked, client_ref, published;
static struct device_node *of_find_node_by_path(const char *path)
{
	struct device_node *nodep = !strcmp(path, "/accdet") ? &acc : &node;
	nodep->refs++;
	return nodep;
}
#define of_device_is_available(n) ((n) && scenario != MISSING)
#define of_device_is_compatible(n, str) (!!(n))
#define of_node_put(n) do { if (n) assert((n)->refs-- > 0); } while (0)
static int of_property_read_u32(struct device_node *n, const char *key, u32 *v)
{
	*v = n == &acc && scenario == WRONG_LINK ? 0 : 0x38b;
	return 0;
}
static struct i2c_client *of_find_i2c_device_by_node(struct device_node *n)
{
	if (scenario == NO_CLIENT) return NULL;
	client_ref++;
	return &tc;
}
#define put_device(dev) assert(client_ref-- > 0)
#define device_trylock(dev) (scenario != LOCKED && ++locked)
#define device_unlock(dev) assert(locked-- == 1)
#define device_is_bound(dev) (scenario == LIVE)
#define of_get_child_by_name(n, key) (connector_node.refs++, &connector_node)
#define of_property_present(n, key) (scenario == SWITCH_PRESENT)
#define kzalloc(size, gfp) (fault() ? NULL : calloc(1, size))
#define kstrdup(s, gfp) (fault() ? NULL : strdup(s))
#define kmemdup(s, sz, gfp) (fault() ? NULL : memcpy(malloc(sz), s, sz))
#define kfree(p) free(p)
static int of_add_property(struct device_node *n, struct property *ref)
{
	assert(n == &connector_node && locked == 1 && !published);
	assert(!strcmp(ref->name, "mode-switch") && ref->length == 4);
	assert(*(u32 *)ref->value == cpu_to_be32(0x38b));
	if (scenario == ADD_FAILED) return -EINVAL;
	published++;
	return 0;
}
#include "host-route.h"

static struct j10_fsa f;
static struct regmap map;
static struct input_dev input;
static struct pinctrl pins;
static struct pinctrl_state uart_on = {true}, uart_off;
static struct typec_mux_dev mux = {&f};
static struct device dev = {&sw};
static struct i2c_client client = {.data = &f};

static void reset(void)
{
	memset(&map, 0, sizeof(map));
	memset(&input, 0, sizeof(input));
	pins.uart = true;
	f = (struct j10_fsa){ .dev = &dev, .input = &input, .map = &map, .pins = &pins,
			      .uart_on = &uart_on, .uart_off = &uart_off };
	map.reg[FSA_STATUS] = 0xa;
	map.reg[FSA_DETECTION] = BIT(2);
	map.reg[FSA_JACK] = BIT(1);
	step = fail_at = 0;
	writes = pin_changes = 0;
	stuck_usb = false;
}
static void send_mode(unsigned int mode, bool alt)
{
	struct typec_mux_state state = {mode, alt};
	assert(!j10_mux_set(&mux, &state));
	assert(!f.lock.held);
}
static void run_after(unsigned int ms)
{
	assert(f.detect.delay == ms);
	f.detect.delay = 0;
	detect_jack(&f.detect.work);
	assert(!f.lock.held);
}
static void restored(void)
{
	assert(!f.reported && !input.hp && !f.audio && !f.restore && !f.detect.delay);
	assert(!f.check_usb && (map.reg[FSA_STATUS] & 0xf) == 0x5);
	assert(pins.uart && map.reg[FSA_FUNCTION] == 0x48);
	assert(map.reg[FSA_SETTINGS] == 0x98 && map.reg[FSA_CONTROL] == 0x18);
}
static void warm_reset(void)
{
	for (int status = 0; status < 256; status++) {
		reset();
		map.reg[FSA_STATUS] = status;
		/* A boot-time SAFE or debug event must not guess the route. */
		send_mode(TYPEC_STATE_SAFE, false);
		send_mode(TYPEC_MODE_DEBUG, false);
		send_mode(TYPEC_STATE_USB, true);
		assert(!step);
		send_mode(TYPEC_STATE_USB, false);
		if ((status & 15) == 0xa) {
			restored();
			assert(writes == 4 && pin_changes == 1);
			send_mode(TYPEC_STATE_USB, false);
			assert(writes == 4 && pin_changes == 1);
		} else {
			assert(step == 1 && !writes && !pin_changes);
		}
		assert(!input.sync && !f.detect.delay);
	}

	/* Read failures are rechecked without assuming the switch state. */
	reset();
	fail_at = -1;
	send_mode(TYPEC_STATE_USB, false);
	for (int i = 0; i < 3; i++) run_after(50);
	assert(step == 4 && !writes && !pin_changes && !f.detect.delay);
	assert(!f.check_usb && !f.restore && !input.sync);
	reset();
	fail_at = 1;
	send_mode(TYPEC_STATE_USB, false);
	assert(!writes && !pin_changes && f.check_usb);
	run_after(50);
	restored();
	assert(writes == 4 && !input.sync);

	/* A new attach or alternate mode supersedes the queued read. */
	reset();
	fail_at = 1;
	send_mode(TYPEC_STATE_USB, false);
	send_mode(TYPEC_MODE_DEBUG, false);
	detect_jack(&f.detect.work);
	assert(!f.check_usb && !f.detect.delay && !writes);
	reset();
	fail_at = 1;
	send_mode(TYPEC_STATE_USB, false);
	send_mode(TYPEC_MODE_AUDIO, false);
	detect_jack(&f.detect.work);
	assert(f.audio && !input.sync && !f.check_usb);
	run_after(200);
	assert(input.hp);
	send_mode(TYPEC_STATE_SAFE, false);
	restored();

	/* On an uncertain post-write read, don't rewrite a working route. */
	reset();
	fail_at = 7;
	send_mode(TYPEC_STATE_USB, false);
	assert(f.check_usb && writes == 4 && !input.sync);
	run_after(50);
	restored();
	assert(writes == 4 && pin_changes == 1);

	/* A switch that ACKed but stayed in analog mode needs another
	 * restore. A permanently stuck switch must not cause a busy loop.
	 */
	for (int recover = 0; recover <= 3; recover++) {
		reset();
		stuck_usb = true;
		send_mode(TYPEC_MODE_AUDIO, false);
		run_after(200);
		assert(input.hp);
		send_mode(TYPEC_STATE_SAFE, false);
		assert(!input.hp && f.check_usb && f.detect.delay == 50);
		unsigned int initial = writes;
		for (int i = 1; i <= 3; i++) {
			if (i == recover) stuck_usb = false;
			run_after(50);
			assert(writes == initial + 4 * i);
			if (i == recover) break;
		}
		assert(!f.detect.delay && !f.check_usb && input.sync == 2);
		if (!recover) {
			assert(f.retries == 3 && map.reg[FSA_STATUS] == 0xa);
			stuck_usb = false;
			send_mode(TYPEC_STATE_USB, false);
		}
		restored();
	}
}

static void cases(void)
{
	unsigned int n = 0;
	for (scenario = OK; scenario <= ADD_FAILED; scenario++) {
		for (int fail = 0; fail <= 3; fail++) {
			reset();
			fail_at = fail;
			assert((publish_mux(&f) == 0) == (scenario == OK && fail == 0));
			assert(!locked && !client_ref && !acc.refs && !node.refs);
			assert(connector_node.refs == published);
			if (published) {
				assert(f.connector == &connector_node);
				free(f.mux_ref->value);
				free(f.mux_ref->name);
				free(f.mux_ref);
				connector_node.refs--;
				published--;
			}
		}
	}
	reset();
	for (int val = 0; val < 16; val++) {
		assert(tcpci_to_typec_cc(val & 3, true) != TYPEC_CC_RA);
		assert(tcpci_to_typec_cc(val >> 2, true) != TYPEC_CC_RA);
	}
	assert(tcpci_to_typec_cc(1, true) == TYPEC_CC_RP_DEF);
	assert(tcpci_to_typec_cc(1, false) == TYPEC_CC_RA);
	map.reg[FSA_STATUS] = 0x5;
	for (int mode = 0; mode < 256; mode++) {
		if (mode != TYPEC_MODE_AUDIO) send_mode(mode, false);
		send_mode(mode, true);
	}
	assert(step == 1 && !writes && !pin_changes && !input.sync && !f.detect.delay);
	warm_reset();

	for (int status = 0; status < 256; status++) {
		for (int event = 0; event < 4; event++) {
			reset();
			map.reg[FSA_STATUS] = status;
			map.reg[FSA_DETECTION] = event & 1 ? BIT(2) : 0;
			map.reg[FSA_JACK] = event & 2 ? BIT(1) : 0;
			send_mode(TYPEC_MODE_AUDIO, false);
			assert(!pins.uart && f.audio && !input.sync);
			assert(map.reg[FSA_CONTROL] == 0 && map.reg[FSA_SETTINGS] == 0x9f);
			assert(map.reg[FSA_FUNCTION] == 0x49);
			send_mode(TYPEC_MODE_AUDIO, false);
			assert(step == 4);
			run_after(200);
			assert(input.hp == ((status & 15) == 10));
			assert(input.sync == (unsigned int)input.hp);
			send_mode(TYPEC_STATE_SAFE, false);
			restored();
			assert(input.sync == 2 * input.mic_reset);
			n++;
		}
	}

	for (int pos = 1; pos <= 15; pos++) {
		reset();
		fail_at = pos;
		send_mode(TYPEC_MODE_AUDIO, false);
		if (f.audio) run_after(200);
		if (pos <= 9) {
			assert(!input.sync && !f.audio && pins.uart && !f.restore);
			if (pos > 1) restored();
		} else {
			assert(input.hp);
			send_mode(TYPEC_STATE_USB, false);
			assert(!input.hp && (f.restore || f.check_usb) && !f.audio);
			run_after(50);
			restored();
		}
	}
	reset();
	send_mode(TYPEC_MODE_AUDIO, false);
	send_mode(TYPEC_STATE_USB, false);
	restored();
	map.reg[FSA_STATUS] = 0xa;
	send_mode(TYPEC_MODE_AUDIO, false);
	detect_jack(&f.detect.work); /* stale worker after a rapid re-plug */
	assert(!input.sync && f.detect.delay == 200);
	run_after(200);
	assert(input.hp);
	fail_at = -1;
	send_mode(TYPEC_MODE_DEBUG, false);
	for (int retry = 0; retry < 3; retry++) run_after(50);
	assert(!f.detect.delay && f.restore && !input.hp && f.retries == 3);
	fail_at = 0;
	send_mode(TYPEC_STATE_USB, false);
	restored();
	send_mode(TYPEC_MODE_AUDIO, false);
	j10_fsa_stop(&client);
	detect_jack(&f.detect.work);
	send_mode(TYPEC_MODE_AUDIO, false);
	restored();
	assert(input.sync == 2);
	printf("PASS %u jack/status combinations, 256 USB states, 15 I/O faults, 32 OF cases, "
	       "sink CC, USB/debug, warm boot, stuck route, replug, retries and shutdown\n", n);
}
int main(void)
{
	cases();
	return 0;
}
