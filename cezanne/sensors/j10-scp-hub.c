// SPDX-License-Identifier: GPL-2.0-only
/* MT6885 v02 mailbox pool and Nanohub transport. No autonomous SCP probe. */
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/sizes.h>
#include <linux/spinlock.h>

#include "j10-scp-hub.h"
#include "j10-scp-memory.h"
#include "j10-pins.h"
#include "hf_sensor_type.h"
#include "mtk_nanohub.h"

struct j10_pin {
	u8 box;
	u8 bit;
	u8 words;
};

static const struct j10_pin incoming[] = {
	J10_READY0, J10_RX0, J10_READY1, J10_RX1,
};
static const struct j10_pin outgoing = J10_TX0;

#define SENSOR_BYTES 48
#define EVENT_BYTES 44
#define FIFO_BYTES (((SZ_1M - offsetof(struct sensor_fifo, data)) / EVENT_BYTES) * EVENT_BYTES)

static_assert(sizeof(union SCP_SENSOR_HUB_DATA) == SENSOR_BYTES);
static_assert(sizeof(struct data_unit_t) == EVENT_BYTES);
static_assert(offsetof(struct sensor_fifo, data) == 16);
static_assert(offsetof(struct SCP_SENSOR_HUB_NOTIFY_RSP, currWp) == 8);
static_assert(offsetof(struct SCP_SENSOR_HUB_NOTIFY_RSP, scp_timestamp) == 16);
static_assert(offsetof(struct SCP_SENSOR_HUB_NOTIFY_RSP, arch_counter) == 24);

static DEFINE_MUTEX(lifecycle);
static DEFINE_MUTEX(tx_lock);
static DEFINE_SPINLOCK(hub_lock);
static DECLARE_COMPLETION(ack);
static struct {
	const struct j10_scp_link *link;
	bool scp_ready;
	bool chre_ready;
	bool configured;
	struct sensor_fifo __iomem *fifo;
	bool timed_out;
	bool pending;
	int result;
	union SCP_SENSOR_HUB_DATA packet;
} hub;

int j10_scp_hub_start(const struct j10_scp_link *link)
{
	unsigned long flags;
	int i, ret = 0;

	if (!link || !link->awake || !link->relax || !link->ready ||
	    !link->push || !link->chre || !link->mbox[outgoing.box].set)
		return -EINVAL;
	for (i = 0; i < ARRAY_SIZE(incoming); i++) {
		const struct j10_scp_mbox *mb = &link->mbox[incoming[i].box];

		if (!mb->base || !mb->clr)
			return -EINVAL;
	}
	mutex_lock(&lifecycle);
	spin_lock_irqsave(&hub_lock, flags);
	if (hub.link)
		ret = -EBUSY;
	else {
		memset(&hub, 0, sizeof(hub));
		hub.link = link;
	}
	spin_unlock_irqrestore(&hub_lock, flags);
	mutex_unlock(&lifecycle);
	return ret;
}
EXPORT_SYMBOL_GPL(j10_scp_hub_start);

void j10_scp_hub_stop(const struct j10_scp_link *link)
{
	unsigned long flags;

	mutex_lock(&lifecycle);
	spin_lock_irqsave(&hub_lock, flags);
	if (link && hub.link == link) {
		hub.link = NULL;
		if (hub.pending) {
			hub.pending = false;
			hub.result = -ESHUTDOWN;
			complete(&ack);
		}
	}
	spin_unlock_irqrestore(&hub_lock, flags);
	/* Drain requests including their final awake release before detaching. */
	mutex_lock(&tx_lock);
	mutex_unlock(&tx_lock);
	mutex_unlock(&lifecycle);
}
EXPORT_SYMBOL_GPL(j10_scp_hub_stop);

/* The core first closes the awake gate. Wait for any current transfer,
 * including its final unlock, before disabling mailbox IRQs.
 */
void j10_scp_hub_drain(void)
{
	mutex_lock(&tx_lock);
	mutex_unlock(&tx_lock);
}
EXPORT_SYMBOL_GPL(j10_scp_hub_drain);

static bool ready(void)
{
	return hub.scp_ready && hub.chre_ready;
}

static void receive_sensor(const u32 *payload, u32 len)
{
	const struct j10_scp_link *link = hub.link;
	union SCP_SENSOR_HUB_DATA msg = {};
	const struct SCP_SENSOR_HUB_NOTIFY_RSP *notify = &msg.notify_rsp;

	if (len < sizeof(msg.rsp) || len > sizeof(msg))
		return;
	memcpy(&msg, payload, len);
	if (msg.rsp.action == SENSOR_HUB_NOTIFY) {
		switch (notify->event) {
		case SCP_INIT_DONE:
			hub.chre_ready = true;
			break;
		case SCP_DIRECT_PUSH:
		case SCP_FIFO_FULL:
			if (hub.configured && len >= sizeof(*notify) &&
			    notify->currWp <= FIFO_BYTES && !(notify->currWp % EVENT_BYTES))
				link->push(link->priv, notify->currWp,
					   notify->scp_timestamp, notify->arch_counter);
			break;
		}
		return;
	}
	if (!hub.pending || len != SENSOR_BYTES ||
	    msg.rsp.sensorType != hub.packet.req.sensorType ||
	    msg.rsp.action != hub.packet.req.action)
		return;
	hub.packet = msg;
	hub.pending = false;
	hub.result = msg.rsp.errCode ? -EREMOTEIO : 0;
	if (!hub.result && msg.rsp.action == SENSOR_HUB_SET_CONFIG)
		hub.configured = true;
	complete(&ack);
}

u32 j10_scp_hub_irq(unsigned int mbox, u32 status)
{
	const struct j10_scp_link *link;
	const struct j10_scp_mbox *mb;
	const struct j10_pin *pin;
	unsigned long flags;
	u32 data[30], consumed = 0;
	bool was_ready, had_system;
	int i;

	if (!mbox || mbox > ARRAY_SIZE(incoming))
		return 0;
	pin = &incoming[mbox - 1];
	if (!(status & BIT(pin->bit)))
		return 0;
	spin_lock_irqsave(&hub_lock, flags);
	link = hub.link;
	if (!link)
		goto out;
	mb = &link->mbox[mbox];
	was_ready = ready();
	had_system = hub.scp_ready;
	for (i = 0; i < pin->words; i++)
		data[i] = readl(mb->base + pin->bit * 8 + i * 4);
	if (pin->words == 1) {
		if (data[0] == 0x180000)
			hub.scp_ready = true;
	} else if (data[1] <= sizeof(data) - 8) {
		if (data[0] == J10_IPI_SENSOR)
			receive_sensor(data + 2, data[1]);
		else if (data[0] == J10_IPI_CHRE && data[1] && ready())
			link->chre(link->priv, (const u8 *)(data + 2), data[1]);
	}
	/* W1C only our pin, including malformed packets, then flush the write. */
	if (link->before_clear)
		link->before_clear();
	consumed = BIT(pin->bit);
	writel(consumed, mb->clr);
	readl(mb->clr);
	if (!had_system && hub.scp_ready && link->system_ready)
		link->system_ready(link->priv);
	if (!was_ready && ready())
		link->ready(link->priv);
out:
	spin_unlock_irqrestore(&hub_lock, flags);
	return consumed;
}
EXPORT_SYMBOL_GPL(j10_scp_hub_irq);

/* Called once, with the link awake and the TX pin available. */
static int publish_fifo(u32 *payload)
{
	struct sensor_fifo __iomem *fifo;
	union SCP_SENSOR_HUB_DATA req = {};
	phys_addr_t base = scp_get_reserve_mem_phys(SENS_MEM_ID);

	fifo = (void __iomem *)(uintptr_t)scp_get_reserve_mem_virt(SENS_MEM_ID);
	if (!fifo || !base || base > U32_MAX ||
	    scp_get_reserve_mem_size(SENS_MEM_ID) != SZ_1M)
		return -ERANGE;
	hub.fifo = fifo;
	writel(0, &fifo->wp);
	writel(0, &fifo->rp);
	writel(FIFO_BYTES, &fifo->fifo_size);
	writel(0, &fifo->reserve);
	req.set_config_req.action = SENSOR_HUB_SET_CONFIG;
	req.set_config_req.bufferBase = base;
	req.set_config_req.bufferSize = SZ_1M;
	memcpy(payload, &req, sizeof(req));
	return 0;
}

/* Bounded copies keep IRQ-off sections short. Notifications carry an exact
 * write position. Reading the live write pointer would consume newer events
 * and make a queued notification appear to describe an entire extra wrap.
 */
int j10_scp_hub_read(u32 wp, struct data_unit_t *events, unsigned int capacity)
{
	struct sensor_fifo __iomem *fifo;
	unsigned long flags;
	u32 rp;
	int count = 0;

	if (!events || !capacity || wp > FIFO_BYTES || wp % EVENT_BYTES)
		return -EINVAL;
	spin_lock_irqsave(&hub_lock, flags);
	fifo = hub.fifo;
	if (!hub.link || !hub.configured || !fifo) {
		count = -ENODEV;
		goto out;
	}
	rp = readl(&fifo->rp);
	if (rp > FIFO_BYTES || rp % EVENT_BYTES ||
	    readl(&fifo->fifo_size) != FIFO_BYTES) {
		count = -EIO;
		goto out;
	}
	while (rp != wp && capacity && count < 16) {
		if (rp == FIFO_BYTES)
			rp = 0;
		if (rp == wp)
			break;
		memcpy_fromio(events + count, (void __iomem *)fifo->data + rp,
			      EVENT_BYTES);
		rp += EVENT_BYTES;
		capacity--;
		count++;
	}
	writel(rp, &fifo->rp);
out:
	spin_unlock_irqrestore(&hub_lock, flags);
	return count;
}
EXPORT_SYMBOL_GPL(j10_scp_hub_read);

static int transfer(u32 id, const u8 *buf, unsigned int len, u8 *response)
{
	const struct j10_scp_link *link;
	const struct j10_scp_mbox *mb;
	unsigned long flags;
	u32 frame[34] = { id, len };
	bool config = !buf;
	int i, retry, ret;

	if (len > sizeof(frame) - 8 || !len)
		return -EMSGSIZE;
	if (buf)
		memcpy(frame + 2, buf, len);
	mutex_lock(&tx_lock);
	spin_lock_irqsave(&hub_lock, flags);
	link = hub.link;
	if (!link || !ready())
		ret = -ENODEV;
	else if (hub.timed_out)
		ret = -EPIPE;
	else if (config && hub.configured)
		ret = -EALREADY;
	else if (!config && !hub.configured)
		ret = -EAGAIN;
	else
		ret = 0;
	spin_unlock_irqrestore(&hub_lock, flags);
	if (ret)
		goto done;
	ret = link->awake(link->priv);
	if (ret)
		goto done;
	mb = &link->mbox[outgoing.box];
	for (retry = 0; retry <= 1000; retry++) {
		spin_lock_irqsave(&hub_lock, flags);
		if (!hub.link)
			ret = -ESHUTDOWN;
		else if (readl(mb->set) & BIT(outgoing.bit))
			ret = -EBUSY;
		else
			ret = config ? publish_fifo(frame + 2) : 0;
		if (!ret) {
			if (id == J10_IPI_SENSOR) {
				memcpy(&hub.packet, frame + 2, SENSOR_BYTES);
				reinit_completion(&ack);
				hub.pending = true;
			}
			for (i = 0; i < outgoing.words; i++)
				writel(frame[i], mb->base + i * 4);
			writel(BIT(outgoing.bit), mb->set);
		}
		spin_unlock_irqrestore(&hub_lock, flags);
		if (ret != -EBUSY)
			break;
		if (retry % 100 == 99)
			usleep_range(1000, 2000);
	}
	link->relax(link->priv);
	if (ret || id != J10_IPI_SENSOR)
		goto done;
	wait_for_completion_timeout(&ack, msecs_to_jiffies(500));
	spin_lock_irqsave(&hub_lock, flags);
	if (hub.pending) {
		/* No sequence ID on this ABI. Only resume after a drained reset. */
		hub.pending = false;
		hub.timed_out = true;
		ret = -ETIMEDOUT;
	} else {
		ret = hub.result;
		if (response && ret != -ESHUTDOWN)
			memcpy(response, &hub.packet, SENSOR_BYTES);
	}
	spin_unlock_irqrestore(&hub_lock, flags);
done:
	mutex_unlock(&tx_lock);
	return ret;
}

int j10_scp_hub_configure(void)
{
	return transfer(J10_IPI_SENSOR, NULL, SENSOR_BYTES, NULL);
}
EXPORT_SYMBOL_GPL(j10_scp_hub_configure);

int mtk_nanohub_ipi_sync(unsigned char *buffer, unsigned int len)
{
	if (!buffer || len != SENSOR_BYTES || buffer[0] >= ID_SENSOR_MAX)
		return -EINVAL;
	switch (buffer[1]) {
	case SENSOR_HUB_GET_DATA:
	case SENSOR_HUB_SET_CUST:
	case SENSOR_HUB_SET_TIMESTAMP:
	case SENSOR_HUB_RAW_DATA:
		return transfer(J10_IPI_SENSOR, buffer, len, buffer);
	default:
		return -EOPNOTSUPP;
	}
}
EXPORT_SYMBOL_GPL(mtk_nanohub_ipi_sync);

int j10_scp_chre_write(const u8 *buf, unsigned int len)
{
	return buf ? transfer(J10_IPI_CHRE, buf, len, NULL) : -EINVAL;
}
EXPORT_SYMBOL_GPL(j10_scp_chre_write);

int j10_scp_chre_consumed(unsigned int bytes)
{
	u32 token = bytes;

	if (!bytes || bytes > (30 - 2) * sizeof(u32))
		return -EINVAL;
	return transfer(J10_IPI_CHREX, (u8 *)&token, sizeof(token), NULL);
}
EXPORT_SYMBOL_GPL(j10_scp_chre_consumed);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Cezanne SCP v02 mailbox and Nanohub transport");
