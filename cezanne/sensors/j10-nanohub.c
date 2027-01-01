// SPDX-License-Identifier: GPL-2.0-only
/* J10 Nanohub v02 to hf_manager. No implicit hardware registration. */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/math64.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/overflow.h>
#include <linux/timekeeping.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include <asm/arch_timer.h>
#include "hf_manager.h"
#include "j10-nanohub.h"
#include "j10-scp-hub.h"
#include "mtk_nanohub.h"

#define J10_COUNTER_HZ 13000000U
#define J10_CHRE_RX 112
#define J10_FRAME_OVERHEAD 14U
#define J10_SYNC 0x31
#define J10_ACK 0
#define J10_NACK 1
#define J10_BUSY 2
#define J10_WRITE 0x1091
#define J10_WP_COUNT 64

static_assert(sizeof(struct ConfigCmd) == 20);
static_assert(sizeof(struct hf_manager_event) == 76);
static_assert(sizeof(struct data_unit_t) == 44);
static_assert(offsetof(struct SCP_SENSOR_HUB_SET_CUST_RSP, getInfo.sensorInfo) == 8);
static_assert(offsetof(struct SCP_SENSOR_HUB_SET_CONFIG_REQ, ap_timestamp) == 16);
static_assert(ID_SENSOR_MAX + ID_OFFSET == SENSOR_TYPE_SENSOR_MAX);

/* Stock sensor_list.c only probes these nine physical handles. */
static const struct {
	u8 type;
	u32 gain;
	u8 cali_words;
} physical[] = {
	{ SENSOR_TYPE_ACCELEROMETER, 1000, 7 },
	{ SENSOR_TYPE_MAGNETIC_FIELD, 100, 9 },
	{ SENSOR_TYPE_GYROSCOPE, 1000000, 12 },
	{ SENSOR_TYPE_LIGHT, 1, 6 },
	{ SENSOR_TYPE_PRESSURE, 100, 2 },
	{ SENSOR_TYPE_PROXIMITY, 1, 4 },
	{ SENSOR_TYPE_SAR, 1, 4 },
	{ SENSOR_TYPE_OIS, 1000000, 2 },
	{ SENSOR_TYPE_LUX_B, 1, 6 },
};

/* MT6885 firmware algorithms are fixed by the J10 SCP image. They have
 * no GET_SENSOR_INFO response and no independent factory calibration.
 * Use the names visible through the stock 16-byte HF fields.
 */
static const struct {
	u8 type;
	u32 gain;
	u32 rate;
	const char *name;
	const char *vendor;
} algorithms[] = {
	{ SENSOR_TYPE_ORIENTATION, 1000, 0, "orientation", "mtk" },
	{ SENSOR_TYPE_ROTATION_VECTOR, 1000000, 0, "rotvec", "mtk" },
	{ SENSOR_TYPE_GAME_ROTATION_VECTOR, 1000000, 0, "grotvec", "mtk" },
	{ SENSOR_TYPE_GEOMAGNETIC_ROTATION_VECTOR, 1000000, 0, "gmrotvec", "mtk" },
	{ SENSOR_TYPE_LINEAR_ACCELERATION, 1000, 0, "linearacc", "mtk" },
	{ SENSOR_TYPE_GRAVITY, 1000, 0, "gravity", "mtk" },
	{ SENSOR_TYPE_SIGNIFICANT_MOTION, 1, SENSOR_RATE_ONESHOT, "significant", "mtk" },
	{ SENSOR_TYPE_STEP_COUNTER, 1, SENSOR_RATE_ONCHANGE, "stepcounter", "mtk" },
	{ SENSOR_TYPE_STEP_DETECTOR, 1, SENSOR_RATE_ONCHANGE, "stepdetector", "mtk" },
	{ SENSOR_TYPE_TILT_DETECTOR, 1, SENSOR_RATE_ONCHANGE, "tiltdetector", "mtk" },
	{ SENSOR_TYPE_IN_POCKET, 1, SENSOR_RATE_ONESHOT, "inpocket", "mtk" },
	{ SENSOR_TYPE_ACTIVITY, 1, 0, "activity", "mtk" },
	{ SENSOR_TYPE_GLANCE_GESTURE, 1, SENSOR_RATE_ONESHOT, "glance", "mtk" },
	{ SENSOR_TYPE_PICK_UP_GESTURE, 1, SENSOR_RATE_ONCHANGE, "pickup", "xiaomi" },
	{ SENSOR_TYPE_WAKE_GESTURE, 1, SENSOR_RATE_ONESHOT, "wake", "mtk" },
	{ SENSOR_TYPE_ANSWER_CALL, 1, SENSOR_RATE_ONESHOT, "answercall", "mtk" },
	{ SENSOR_TYPE_STATIONARY_DETECT, 1, SENSOR_RATE_ONESHOT, "stationary", "mtk" },
	{ SENSOR_TYPE_MOTION_DETECT, 1, SENSOR_RATE_ONESHOT, "motion", "mtk" },
	{ SENSOR_TYPE_DEVICE_ORIENTATION, 1, SENSOR_RATE_ONCHANGE, "devori", "mtk" },
	{ SENSOR_TYPE_GEOFENCE, 1, SENSOR_RATE_ONCHANGE, "geofence", "mtk" },
	{ SENSOR_TYPE_FLOOR_COUNTER, 1, SENSOR_RATE_ONCHANGE, "floor", "mtk" },
	{ SENSOR_TYPE_FLAT, 1, SENSOR_RATE_ONESHOT, "flat", "mtk" },
	{ SENSOR_TYPE_RGBW, 1, 0, "rgbw", "mtk" },
	{ SENSOR_TYPE_PS_FACTORY_STRM, 1, 0, "prox_factory_st", "xiaomi" },
	{ SENSOR_TYPE_ALS_FACTORY_STRM, 1, 0, "als_factory_str", "xiaomi" },
	{ SENSOR_TYPE_ELEVATOR_DETECT, 1, 0, "elevator_detect", "xiaomi" },
	{ SENSOR_TYPE_FOD, 1, 0, "fod", "xiaomi" },
	{ SENSOR_TYPE_AOD, 1, 0, "aod", "xiaomi" },
	{ SENSOR_TYPE_NONUI, 1, 0, "nonui", "xiaomi" },
	{ SENSOR_TYPE_FREE_FALL, 1, 0, "free_fall", "xiaomi" },
	{ SENSOR_TYPE_LIGHT_SMD, 1, 0, "light_smd", "xiaomi" },
	{ SENSOR_TYPE_SAR_ALGO, 1, 0, "sar_algo", "xiaomi" },
	{ SENSOR_TYPE_SAR_ALGO_1, 1, 0, "sar_algo_1", "xiaomi" },
	{ SENSOR_TYPE_DBTAP, 1, 0, "dbtap", "xiaomi" },
};

struct j10_sample {
	u64 ap_ns, hub_ns, counter, ap_counter;
	u32 wp;
};

struct j10_filter {
	u64 last;
	s64 samples[16], offset;
	unsigned int next, count;
};

struct j10_channel {
	u64 latency;
	u32 rate;
	u8 cali_words;
	bool enabled, registered;
	s64 last_ns;
};

struct j10_reply {
	unsigned int bytes;
	u8 data[J10_CHRE_RX];
};

static DEFINE_MUTEX(nano_lock);
static DEFINE_MUTEX(io_lock);
static DEFINE_SPINLOCK(rx_lock);
static struct {
	struct platform_device *pdev;
	void (*fault)(void *priv, int error);
	void *priv;
	struct hf_device hf;
	struct sensor_info info[ARRAY_SIZE(physical) + ARRAY_SIZE(algorithms)];
	struct j10_channel sensor[SENSOR_TYPE_SENSOR_MAX];
	struct work_struct work;
	struct delayed_work sync;
	struct j10_sample wp[J10_WP_COUNT];
	unsigned int head, tail;
	struct j10_filter clock;
	struct j10_reply reply;
	struct completion received;
	atomic_t error, paused;
	u32 seq;
	bool waiting, published;
} nano;

static void fail(void *priv, int code)
{
	if (atomic_cmpxchg(&nano.error, 0, code))
		return;
	complete(&nano.received);
	nano.fault(nano.priv, code);
}

static int sensor_request(union SCP_SENSOR_HUB_DATA *req)
{
	int ret = atomic_read(&nano.error);

	if (!ret)
		ret = mtk_nanohub_ipi_sync((u8 *)req, sizeof(*req));
	if (ret == -ETIMEDOUT || ret == -EPIPE)
		fail(NULL, ret);
	return ret;
}

static void register_algorithms(void)
{
	static const u8 required[] = {
		SENSOR_TYPE_ACCELEROMETER, SENSOR_TYPE_MAGNETIC_FIELD,
		SENSOR_TYPE_GYROSCOPE, SENSOR_TYPE_LIGHT,
		SENSOR_TYPE_PROXIMITY, SENSOR_TYPE_LUX_B,
	};
	unsigned int i;

	/* Keep partial discovery usable without assuming a full J10 hub. */
	for (i = 0; i < ARRAY_SIZE(required); i++)
		if (!nano.sensor[required[i]].registered)
			return;

	for (i = 0; i < ARRAY_SIZE(algorithms); i++) {
		struct sensor_info *dst = &nano.info[nano.hf.support_size++];
		u8 type = algorithms[i].type;

		dst->sensor_type = type;
		dst->gain = algorithms[i].gain;
		strscpy(dst->name, algorithms[i].name, sizeof(dst->name));
		strscpy(dst->vendor, algorithms[i].vendor, sizeof(dst->vendor));
		nano.sensor[type].rate = algorithms[i].rate;
		nano.sensor[type].registered = true;
	}
}

static int discover(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(physical); i++) {
		union SCP_SENSOR_HUB_DATA req = {};
		struct sensorInfo_t *reply = &req.set_cust_rsp.getInfo.sensorInfo;
		struct sensor_info *dst = &nano.info[nano.hf.support_size];
		u8 type = physical[i].type;
		int ret;

		req.set_cust_req.sensorType = type - ID_OFFSET;
		req.set_cust_req.action = SENSOR_HUB_SET_CUST;
		req.set_cust_req.getInfo.action = CUST_ACTION_GET_SENSOR_INFO;
		ret = sensor_request(&req);
		if (ret == -EREMOTEIO)
			continue;
		if (ret)
			return ret;
		if (req.set_cust_rsp.getInfo.action != CUST_ACTION_GET_SENSOR_INFO ||
		    !reply->name[0])
			return -EPROTO;
		dst->sensor_type = type;
		dst->gain = physical[i].gain;
		strscpy(dst->name, reply->name, sizeof(dst->name));
		if (type == SENSOR_TYPE_MAGNETIC_FIELD && reply->mag_dev_info.libname[0])
			strscpy(dst->vendor, reply->mag_dev_info.libname, sizeof(dst->vendor));
		else
			strscpy(dst->vendor, type == SENSOR_TYPE_LUX_B ? "xiaomi" : "mtk",
				sizeof(dst->vendor));
		nano.sensor[type].registered = true;
		nano.sensor[type].cali_words = physical[i].cali_words;
		if (type == SENSOR_TYPE_PROXIMITY)
			nano.sensor[type].rate = SENSOR_RATE_ONCHANGE;
		nano.hf.support_size++;
	}
	register_algorithms();
	return nano.hf.support_size ? 0 : -ENODEV;
}

/* nanohub/comms.c processes little-endian words, padding the last with
 * zeroes. The packet and CRC are both unaligned. No final XOR.
 */
static u32 packet_crc(const u8 *data, unsigned int bytes)
{
	u32 crc = U32_MAX;

	while (bytes) {
		unsigned int n = min(bytes, 4U);
		unsigned int i;

		for (i = 0; i < n; i++)
			crc ^= (u32)data[i] << (i * 8);
		for (i = 0; i < 32; i++)
			crc = crc & BIT(31) ? (crc << 1) ^ 0x04c11db7 : crc << 1;
		bytes -= n;
		data += n;
	}
	return crc;
}

/* v02 nanohub/comms.c get_reply() reads another frame only for an
 * explicit ACK. A matching WRITE can be the first and only response.
 */
enum j10_response {
	J10_COMPLETE,
	J10_EXPECT_WRITE,
};

static int check_reply(const struct j10_reply *msg, u32 seq, bool first)
{
	const u8 *p = msg->data;
	unsigned int bytes = msg->bytes;
	u32 reason;

	if (bytes < J10_FRAME_OVERHEAD || bytes > sizeof(msg->data) ||
	    p[0] != J10_SYNC || get_unaligned_le32(p + 1) != seq ||
	    bytes != p[9] + J10_FRAME_OVERHEAD ||
	    get_unaligned_le32(p + bytes - 4) != packet_crc(p, bytes - 4))
		return -EBADMSG;
	reason = get_unaligned_le32(p + 5);
	if (reason == J10_BUSY)
		return -EBUSY;
	if (reason == J10_NACK)
		return -EREMOTEIO;
	if (first && reason == J10_ACK)
		return J10_EXPECT_WRITE;
	if (reason != J10_WRITE || p[9] != 1)
		return -EPROTO;
	return p[10] ? 0 : -EREMOTEIO;
}

/* CHRE sends at most one packet until it receives its CHREX token. */
static void chre(void *priv, const u8 *buf, unsigned int bytes)
{
	unsigned long flags;
	bool valid, waiting;
	unsigned int pending;

	spin_lock_irqsave(&rx_lock, flags);
	waiting = nano.waiting;
	pending = nano.reply.bytes;
	valid = waiting && !pending && bytes && bytes <= sizeof(nano.reply.data);
	if (valid) {
		memcpy(nano.reply.data, buf, bytes);
		nano.reply.bytes = bytes;
		complete(&nano.received);
	}
	spin_unlock_irqrestore(&rx_lock, flags);
	if (!valid) {
		pr_err("j10-scp: CHRE unexpected RX waiting=%d pending=%u bytes=%u\n",
		       waiting, pending, bytes);
		fail(NULL, -EPROTO);
	}
}

static int receive_reply(u32 seq, bool first)
{
	struct j10_reply msg;
	unsigned long flags;
	int ret;

	if (!wait_for_completion_timeout(&nano.received, msecs_to_jiffies(100)))
		return -ETIMEDOUT;
	ret = atomic_read(&nano.error);
	if (ret)
		return ret;
	spin_lock_irqsave(&rx_lock, flags);
	msg = nano.reply;
	nano.reply.bytes = 0;
	spin_unlock_irqrestore(&rx_lock, flags);
	ret = j10_scp_chre_consumed(msg.bytes);
	if (!ret)
		ret = check_reply(&msg, seq, first);
	if (seq <= 3 || ret < 0)
		pr_info("j10-scp: CHRE seq=%u first=%d bytes=%u rx=%u reason=%#x len=%u rc=%d\n",
			seq, first, msg.bytes,
			msg.bytes >= 5 ? get_unaligned_le32(msg.data + 1) : 0,
			msg.bytes >= 9 ? get_unaligned_le32(msg.data + 5) : 0,
			msg.bytes >= 10 ? msg.data[9] : 0, ret);
	return ret;
}

/* hf_manager holds manager_lock throughout control operations. */
static int write_cmd(int type, u8 op, const struct j10_channel *cfg, const s32 *data, u8 words)
{
	u8 frame[10 + sizeof(struct ConfigCmd) + sizeof_field(struct hf_manager_cmd, data) + 4] = {};
	struct ConfigCmd *cmd = (void *)(frame + 10);
	unsigned int len = sizeof(*cmd) + words * sizeof(s32);
	unsigned long flags;
	u32 seq;
	int ret;

	if (len + J10_FRAME_OVERHEAD > sizeof(frame) || (words && !data))
		return -EMSGSIZE;
	ret = atomic_read(&nano.error);
	if (ret)
		return ret;
	seq = ++nano.seq;
	frame[0] = J10_SYNC;
	put_unaligned_le32(seq, frame + 1);
	put_unaligned_le32(J10_WRITE, frame + 5);
	frame[9] = len;
	cmd->evtType = EVT_NO_SENSOR_CONFIG_EVENT;
	cmd->sensorType = type;
	cmd->cmd = op;
	if (cfg) {
		cmd->latency = cfg->latency;
		cmd->rate = cfg->rate;
	}
	if (words)
		memcpy(cmd->data, data, words * sizeof(s32));
	put_unaligned_le32(packet_crc(frame, 10 + len), frame + 10 + len);
	spin_lock_irqsave(&rx_lock, flags);
	reinit_completion(&nano.received);
	nano.waiting = true;
	spin_unlock_irqrestore(&rx_lock, flags);
	ret = j10_scp_chre_write(frame, len + J10_FRAME_OVERHEAD);
	if (!ret)
		ret = receive_reply(seq, true);
	if (ret == J10_EXPECT_WRITE)
		ret = receive_reply(seq, false);
	spin_lock_irqsave(&rx_lock, flags);
	nano.waiting = false;
	spin_unlock_irqrestore(&rx_lock, flags);
	if (ret && ret != -EREMOTEIO && ret != -EBUSY) {
		pr_err("j10-scp: CHRE tx seq=%u type=%d op=%u rc=%d\n", seq, type, op, ret);
		fail(NULL, ret);
	}
	return ret;
}

/* Hold the PM gate over the whole exchange including CHREX tokens. */
static int send_cmd(int type, u8 op, const struct j10_channel *cfg, const s32 *data, u8 words)
{
	int ret;

	mutex_lock(&io_lock);
	ret = atomic_read(&nano.paused) ? -EAGAIN : write_cmd(type, op, cfg, data, words);
	mutex_unlock(&io_lock);
	return ret;
}

static bool present(int type)
{
	return type > 0 && type < SENSOR_TYPE_SENSOR_MAX && nano.sensor[type].registered;
}

static int enable(struct hf_device *hf, int type, int on)
{
	struct j10_channel *cfg;
	int ret;

	if (!present(type))
		return -ENODEV;
	cfg = &nano.sensor[type];
	ret = send_cmd(type, on ? CONFIG_CMD_ENABLE : CONFIG_CMD_DISABLE, cfg, NULL, 0);
	if (!ret)
		cfg->enabled = on;
	return ret;
}

static int batch(struct hf_device *hf, int type, s64 delay, s64 latency)
{
	struct j10_channel *cfg;
	u32 old_rate;
	u64 old_latency, rate;
	int ret;

	if (!present(type) || delay < 0 || latency < 0)
		return -EINVAL;
	ret = atomic_read(&nano.error);
	if (ret)
		return ret;
	cfg = &nano.sensor[type];
	old_rate = cfg->rate;
	old_latency = cfg->latency;
	if (delay && cfg->rate != SENSOR_RATE_ONCHANGE && cfg->rate != SENSOR_RATE_ONESHOT) {
		rate = div64_u64(1024000000000ULL, delay);
		if (!rate || rate >= SENSOR_RATE_ONCHANGE)
			return -ERANGE;
		cfg->rate = rate;
	}
	cfg->latency = latency;
	if (!cfg->enabled)
		return 0;
	ret = send_cmd(type, CONFIG_CMD_ENABLE, cfg, NULL, 0);
	if (ret) {
		cfg->rate = old_rate;
		cfg->latency = old_latency;
	}
	return ret;
}

static int flush(struct hf_device *hf, int type)
{
	if (!present(type) || !nano.sensor[type].enabled)
		return -EINVAL;
	return send_cmd(type, CONFIG_CMD_FLUSH, &nano.sensor[type], NULL, 0);
}

static int calibrate(struct hf_device *hf, int type)
{
	if (!present(type))
		return -ENODEV;
	if (!nano.sensor[type].cali_words)
		return -EOPNOTSUPP;
	return send_cmd(type, CONFIG_CMD_CALIBRATE, &nano.sensor[type], NULL, 0);
}

static int selftest(struct hf_device *hf, int type)
{
	if (!present(type))
		return -ENODEV;
	if (!nano.sensor[type].cali_words)
		return -EOPNOTSUPP;
	return send_cmd(type, CONFIG_CMD_SELF_TEST, &nano.sensor[type], NULL, 0);
}

static int configure(struct hf_device *hf, int type, s32 *data)
{
	u8 words;

	if (!present(type) || !data)
		return -EINVAL;
	if (!nano.sensor[type].cali_words)
		return -EOPNOTSUPP;
	words = nano.sensor[type].cali_words;
	if (type == SENSOR_TYPE_LIGHT && (data[0] == 13 || data[0] == 14))
		words = 4;
	/* Reject stock gyro and magnetometer lengths above the 8-word ABI. */
	return send_cmd(type, CONFIG_CMD_CFG_DATA, NULL, data, words);
}

static int rawdata(struct hf_device *hf, int type, int on)
{
	union SCP_SENSOR_HUB_DATA req = {};
	int ret;

	if (!present(type))
		return -ENODEV;
	if (!nano.sensor[type].cali_words)
		return -EOPNOTSUPP;
	req.req.sensorType = type - ID_OFFSET;
	req.req.action = SENSOR_HUB_RAW_DATA;
	req.req.data[0] = !!on;
	mutex_lock(&io_lock);
	ret = atomic_read(&nano.paused) ? -EAGAIN : sensor_request(&req);
	mutex_unlock(&io_lock);
	return ret;
}

/* Measure AP time and CNTVCT as a pair. The remote sample includes its
 * own counter, so the transfer delay is subtracted from AP boottime.
 */
static void clock_pair(u64 *ns, u64 *counter)
{
	unsigned long flags;

	local_irq_save(flags);
	*ns = ktime_get_boottime_ns();
	*counter = __arch_counter_get_cntvct();
	local_irq_restore(flags);
}

static int sync_clock(void)
{
	union SCP_SENSOR_HUB_DATA req = {};

	req.set_config_req.action = SENSOR_HUB_SET_TIMESTAMP;
	clock_pair(&req.set_config_req.ap_timestamp, &req.set_config_req.arch_counter);
	return sensor_request(&req);
}

static void resync(struct work_struct *work)
{
	int ret;

	if (atomic_read(&nano.error) || atomic_read(&nano.paused))
		return;
	ret = sync_clock();
	if (ret)
		fail(NULL, ret);
	else if (!atomic_read(&nano.error) && !atomic_read(&nano.paused))
		schedule_delayed_work(&nano.sync, msecs_to_jiffies(10000));
}

/* Preserve the stock 16-point moving average, 10 ms minimum interval and
 * 10 second reset window. Reject stale or impossible counter pairs.
 */
static int update_clock(struct j10_filter *f, const struct j10_sample *s)
{
	u64 cycles = s->ap_counter - s->counter;
	u64 delta;
	s64 sum = 0;
	unsigned int i;

	if (cycles > J10_COUNTER_HZ || !s->hub_ns || s->hub_ns > S64_MAX / 32 ||
	    s->ap_ns > S64_MAX / 32 || s->ap_ns < f->last)
		return -ERANGE;
	delta = div64_u64(cycles * NSEC_PER_SEC, J10_COUNTER_HZ);
	if (delta > s->ap_ns)
		return -ERANGE;
	if (!f->count || s->ap_ns - f->last > 10ULL * NSEC_PER_SEC) {
		f->count = 0;
		f->next = 0;
	} else if (s->ap_ns - f->last < 10 * NSEC_PER_MSEC) {
		return 0;
	}
	f->last = s->ap_ns;
	f->samples[f->next++] = (s64)(s->ap_ns - delta) - (s64)s->hub_ns;
	f->next %= ARRAY_SIZE(f->samples);
	if (f->count < ARRAY_SIZE(f->samples))
		f->count++;
	for (i = 0; i < f->count; i++)
		sum += f->samples[i];
	f->offset = div_s64(sum, f->count);
	return 0;
}

static int decode(const struct data_unit_t *src, struct hf_manager_event *out, s64 offset)
{
	unsigned int type = src->sensor_type + ID_OFFSET;
	unsigned int start = 0, count = 6;
	bool vector = type == SENSOR_TYPE_ACCELEROMETER || type == SENSOR_TYPE_GYROSCOPE ||
		      type == SENSOR_TYPE_MAGNETIC_FIELD;
	s64 ns;

	if (!present(type) || src->flush_action > RAW_ACTION)
		return -EINVAL;
	if (src->time_stamp > S64_MAX ||
	    check_add_overflow((s64)src->time_stamp, offset, &ns))
		return -ERANGE;
	if (src->flush_action == DATA_ACTION &&
	    (!src->time_stamp || ns <= nano.sensor[type].last_ns))
		return -ESTALE;
	memset(out, 0, sizeof(*out));
	out->timestamp = ns > 0 ? ns : 0;
	out->sensor_type = type;
	out->action = src->flush_action;
	switch (out->action) {
	case DATA_ACTION:
		if (vector) {
			out->accurancy = src->accelerometer_t.status;
		} else if (type == SENSOR_TYPE_ORIENTATION ||
			   type == SENSOR_TYPE_ROTATION_VECTOR ||
			   type == SENSOR_TYPE_GAME_ROTATION_VECTOR ||
			   type == SENSOR_TYPE_GEOMAGNETIC_ROTATION_VECTOR) {
			out->accurancy = src->orientation_t.status;
			count = 4;
		} else if (type == SENSOR_TYPE_GRAVITY ||
			   type == SENSOR_TYPE_LINEAR_ACCELERATION) {
			out->accurancy = src->accelerometer_t.status;
			count = 3;
		} else if (type == SENSOR_TYPE_STEP_COUNTER ||
			   type == SENSOR_TYPE_STEP_DETECTOR ||
			   type == SENSOR_TYPE_TILT_DETECTOR ||
			   type == SENSOR_TYPE_DEVICE_ORIENTATION ||
			   type == SENSOR_TYPE_PICK_UP_GESTURE ||
			   type == SENSOR_TYPE_SIGNIFICANT_MOTION ||
			   type == SENSOR_TYPE_WAKE_GESTURE ||
			   type == SENSOR_TYPE_GLANCE_GESTURE ||
			   type == SENSOR_TYPE_IN_POCKET || type == SENSOR_TYPE_FLAT ||
			   type == SENSOR_TYPE_STATIONARY_DETECT ||
			   type == SENSOR_TYPE_MOTION_DETECT ||
			   type == SENSOR_TYPE_ANSWER_CALL) {
			count = 1;
		} else if (type == SENSOR_TYPE_PROXIMITY) {
			out->word[0] = src->proximity_t.oneshot;
			out->word[1] = src->proximity_t.steps;
			return 0;
		} else if (type == SENSOR_TYPE_PRESSURE) {
			out->accurancy = src->pressure_t.status;
			count = 1;
		} else if (type == SENSOR_TYPE_LIGHT) {
			count = 1;
		} else if (type == SENSOR_TYPE_SAR) {
			count = 3;
		}
		break;
	case BIAS_ACTION:
		if (!vector)
			return -EINVAL;
		start = 3;
		count = 3;
		break;
	case CALI_ACTION:
		if (vector)
			out->accurancy = src->accelerometer_t.status;
		if (type == SENSOR_TYPE_ACCELEROMETER || type == SENSOR_TYPE_GYROSCOPE ||
		    type == SENSOR_TYPE_SAR) {
			start = 3;
			count = 3;
		} else if (type == SENSOR_TYPE_PROXIMITY) {
			count = 4;
		} else if (type == SENSOR_TYPE_PRESSURE) {
			count = 2;
		} else if (type == SENSOR_TYPE_OIS) {
			count = 3;
		}
		break;
	case TEMP_ACTION:
		if (type != SENSOR_TYPE_GYROSCOPE)
			return -EINVAL;
		out->accurancy = src->gyroscope_t.status;
		break;
	case TEST_ACTION:
		if (!vector)
			return -EINVAL;
		out->word[0] = src->accelerometer_t.status;
		return 0;
	}
	memcpy(out->word, &src->data[start], count * sizeof(s32));
	return 0;
}

static int deliver(const struct data_unit_t *src)
{
	struct hf_manager *manager = nano.hf.manager;
	struct hf_manager_event event;
	int ret, full_waits = 0;

	ret = decode(src, &event, nano.clock.offset);
	if (ret)
		return 0;
	do {
		ret = atomic_read(&nano.error);
		if (ret)
			return ret;
		ret = manager->report(manager, &event);
		if (ret == -EAGAIN) {
			/* A frozen full reader cannot make progress during suspend. */
			if (atomic_read(&nano.paused) && ++full_waits == 16)
				return -ENOBUFS;
			usleep_range(2000, 4000);
		}
	} while (ret == -EAGAIN);
	if (!ret && event.action == DATA_ACTION)
		nano.sensor[event.sensor_type].last_ns = event.timestamp;
	return ret;
}

static int drain(const struct j10_sample *req)
{
	struct data_unit_t events[16];
	int count, i, ret;

	ret = update_clock(&nano.clock, req);
	if (ret)
		return ret;
	do {
		count = j10_scp_hub_read(req->wp, events, ARRAY_SIZE(events));
		if (count < 0)
			return count;
		for (i = 0; i < count; i++) {
			ret = deliver(&events[i]);
			if (ret)
				return ret;
		}
	} while (count);
	return 0;
}

static void pump(struct work_struct *work)
{
	unsigned long flags;
	struct j10_sample cur;
	int ret;

	for (;;) {
		spin_lock_irqsave(&rx_lock, flags);
		if (atomic_read(&nano.error) || atomic_read(&nano.paused) ||
		    nano.tail == nano.head || !nano.published) {
			spin_unlock_irqrestore(&rx_lock, flags);
			return;
		}
		cur = nano.wp[nano.tail++ % J10_WP_COUNT];
		spin_unlock_irqrestore(&rx_lock, flags);
		ret = drain(&cur);
		if (ret) {
			fail(NULL, ret);
			return;
		}
	}
}

static void push(void *priv, u32 wp, u64 timestamp, u64 counter)
{
	struct j10_sample *slot;
	unsigned long flags;

	spin_lock_irqsave(&rx_lock, flags);
	if (atomic_read(&nano.error))
		goto out;
	if (nano.head - nano.tail == J10_WP_COUNT) {
		spin_unlock_irqrestore(&rx_lock, flags);
		fail(NULL, -ENOBUFS);
		return;
	}
	slot = &nano.wp[nano.head++ % J10_WP_COUNT];
	slot->wp = wp;
	slot->hub_ns = timestamp;
	slot->counter = counter;
	clock_pair(&slot->ap_ns, &slot->ap_counter);
	if (nano.published && !atomic_read(&nano.paused))
		schedule_work(&nano.work);
out:
	spin_unlock_irqrestore(&rx_lock, flags);
}

/* Preserve pending FIFO notifications across suspend. The first sample
 * after resume must establish a fresh AP to SCP timestamp offset.
 */
int j10_nanohub_sleep(struct platform_device *pdev, bool suspend)
{
	unsigned long flags;
	int ret;

	mutex_lock(&nano_lock);
	if (!pdev || nano.pdev != pdev || !nano.published) {
		ret = -ENODEV;
		goto out;
	}
	ret = atomic_read(&nano.error);
	if (ret || suspend == !!atomic_read(&nano.paused))
		goto out;
	mutex_lock(&io_lock);
	if (suspend) {
		atomic_set(&nano.paused, 1);
		cancel_delayed_work_sync(&nano.sync);
		cancel_work_sync(&nano.work);
		ret = atomic_read(&nano.error);
		if (!ret)
			ret = j10_scp_core_sleep(pdev, true);
	} else {
		ret = j10_scp_core_sleep(pdev, false);
		if (!ret) {
			memset(&nano.clock, 0, sizeof(nano.clock));
			ret = sync_clock();
		}
		if (ret)
			fail(NULL, ret);
	}
	if (suspend == !!ret && !atomic_read(&nano.error)) {
		/* Resume succeeded or suspend was rejected before losing power. */
		spin_lock_irqsave(&rx_lock, flags);
		atomic_set(&nano.paused, 0);
		if (nano.tail != nano.head)
			schedule_work(&nano.work);
		schedule_delayed_work(&nano.sync, msecs_to_jiffies(10000));
		spin_unlock_irqrestore(&rx_lock, flags);
	}
	mutex_unlock(&io_lock);
out:
	mutex_unlock(&nano_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_nanohub_sleep);

static void shutdown(void)
{
	unsigned long flags;

	spin_lock_irqsave(&rx_lock, flags);
	nano.published = false;
	atomic_set(&nano.error, -ESHUTDOWN);
	complete(&nano.received);
	spin_unlock_irqrestore(&rx_lock, flags);
	cancel_delayed_work_sync(&nano.sync);
	cancel_work_sync(&nano.work);
	if (nano.hf.manager) {
		hf_manager_destroy(nano.hf.manager);
		hf_device_unregister(&nano.hf);
	}
	j10_scp_core_stop(nano.pdev);
	nano.pdev = NULL;
}

int j10_nanohub_start(struct platform_device *pdev, const struct j10_scp_client *owner)
{
	struct j10_scp_client client;
	unsigned long flags;
	int ret;

	if (!pdev || !owner || !owner->fault)
		return -EINVAL;
	if (arch_timer_get_cntfrq() != J10_COUNTER_HZ)
		return -ERANGE;
	mutex_lock(&nano_lock);
	if (nano.pdev) {
		ret = -EBUSY;
		goto out;
	}
	memset(&nano, 0, sizeof(nano));
	nano.pdev = pdev;
	nano.priv = owner->priv;
	nano.fault = owner->fault;
	atomic_set(&nano.error, 0);
	init_completion(&nano.received);
	INIT_WORK(&nano.work, pump);
	INIT_DELAYED_WORK(&nano.sync, resync);
	nano.hf = (struct hf_device) {
		.dev_name = "mtk_nanohub",
		.device_poll = HF_DEVICE_IO_INTERRUPT,
		.device_bus = HF_DEVICE_IO_ASYNC,
		.support_list = nano.info,
		.enable = enable,
		.batch = batch,
		.flush = flush,
		.calibration = calibrate,
		.config_cali = configure,
		.selftest = selftest,
		.rawdata = rawdata,
	};
	client = *owner;
	client.push = push;
	client.chre = chre;
	client.fault = fail;
	ret = j10_scp_core_start(pdev, &client);
	if (ret) {
		nano.pdev = NULL;
		goto out;
	}
	ret = discover();
	if (!ret)
		ret = sync_clock();
	if (!ret)
		ret = hf_device_register(&nano.hf);
	if (!ret) {
		ret = hf_manager_create(&nano.hf);
		if (ret)
			hf_device_unregister(&nano.hf);
	}
	if (!ret) {
		spin_lock_irqsave(&rx_lock, flags);
		ret = atomic_read(&nano.error);
		if (!ret) {
			nano.published = true;
			schedule_work(&nano.work);
			schedule_delayed_work(&nano.sync, msecs_to_jiffies(10000));
		}
		spin_unlock_irqrestore(&rx_lock, flags);
	}
	if (ret)
		shutdown();
out:
	mutex_unlock(&nano_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_nanohub_start);

void j10_nanohub_stop(struct platform_device *pdev)
{
	mutex_lock(&nano_lock);
	if (pdev && nano.pdev == pdev)
		shutdown();
	mutex_unlock(&nano_lock);
}
EXPORT_SYMBOL_GPL(j10_nanohub_stop);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne Nanohub physical sensor discovery, CHRE control and reporting");
