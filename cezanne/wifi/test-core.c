// SPDX-License-Identifier: GPL-2.0-only
/* Local registration checks. No HCI commands, scans or RF state changes. */
#include <errno.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <linux/nl80211.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

/* Match include/net/bluetooth/hci_sock.h without needing libbluetooth. */
#define HCIGETDEVLIST _IOR('H', 210, int)

static int check_hci(void)
{
	struct {
		uint16_t count;
		struct { uint16_t id; uint32_t flags; } devices[16];
	} list = { .count = 16 };
	int fd = socket(AF_BLUETOOTH, SOCK_RAW | SOCK_CLOEXEC, 1);
	int err;

	if (fd < 0)
		return -errno;
	err = ioctl(fd, HCIGETDEVLIST, &list) < 0 ? -errno : 0;
	close(fd);
	if (err)
		return err;
	if (list.count > 16)
		return -EPROTO;
	printf("HCI ioctl OK, Linux controllers=%u\n", list.count);
	return 0;
}

struct attrs {
	const unsigned char *data;
	size_t size;
};

static const struct nlattr *next_attr(struct attrs *in, struct attrs *value)
{
	const struct nlattr *a = (const void *)in->data;
	size_t len;

	if (in->size < NLA_HDRLEN || a->nla_len < NLA_HDRLEN)
		return NULL;
	len = NLA_ALIGN(a->nla_len);
	if (len > in->size)
		return NULL;
	value->data = in->data + NLA_HDRLEN;
	value->size = a->nla_len - NLA_HDRLEN;
	in->data += len;
	in->size -= len;
	return a;
}

static int query(int fd, const struct nlmsghdr *req, uint8_t reply_cmd,
		 struct attrs *reply)
{
	struct sockaddr_nl addr = { .nl_family = AF_NETLINK };
	socklen_t addr_len = sizeof(addr);
	struct nlmsghdr *h = (void *)reply->data;
	struct genlmsghdr *g = NLMSG_DATA(h);
	ssize_t n;

	if (sendto(fd, req, req->nlmsg_len, 0, (void *)&addr, sizeof(addr)) < 0)
		return -errno;
	n = recvfrom(fd, h, reply->size, MSG_TRUNC, (void *)&addr, &addr_len);
	if (n < 0)
		return -errno;
	if (addr_len != sizeof(addr) || addr.nl_pid || (size_t)n > reply->size ||
	    !NLMSG_OK(h, n) || h->nlmsg_seq != req->nlmsg_seq)
		return -EPROTO;
	if (h->nlmsg_type == NLMSG_ERROR && h->nlmsg_len >= NLMSG_LENGTH(sizeof(struct nlmsgerr))) {
		struct nlmsgerr *error = NLMSG_DATA(h);

		return error->error < 0 ? error->error : -EPROTO;
	}
	if (h->nlmsg_type != req->nlmsg_type || h->nlmsg_len < NLMSG_LENGTH(GENL_HDRLEN) ||
	    g->cmd != reply_cmd)
		return -EPROTO;
	reply->data += NLMSG_LENGTH(GENL_HDRLEN);
	reply->size = h->nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN);
	return 0;
}

static int show_reg(struct attrs attrs)
{
	struct attrs val, rule, field;
	const struct nlattr *a;
	unsigned int rules = 0;
	uint32_t start = 0, end = 0;
	char country[3] = {};

	while ((a = next_attr(&attrs, &val))) {
		if (a->nla_type == NL80211_ATTR_REG_ALPHA2 && val.size == 3)
			memcpy(country, val.data, 2);
		if ((a->nla_type & NLA_TYPE_MASK) != NL80211_ATTR_REG_RULES)
			continue;
		while (next_attr(&val, &rule)) {
			rules++;
			while ((a = next_attr(&rule, &field))) {
				if (rules != 1 || field.size != sizeof(uint32_t))
					continue;
				if (a->nla_type == NL80211_ATTR_FREQ_RANGE_START)
					memcpy(&start, field.data, sizeof(start));
				if (a->nla_type == NL80211_ATTR_FREQ_RANGE_END)
					memcpy(&end, field.data, sizeof(end));
			}
			if (rule.size)
				return -EPROTO;
		}
		if (val.size)
			return -EPROTO;
	}
	if (attrs.size || !country[0] || !country[1] || !rules || !start || start >= end)
		return -EPROTO;
	printf("GET_REG country=%s rules=%u first=%u-%u kHz\n", country, rules, start, end);
	return 0;
}

static int check_wifi(int fd)
{
	struct timeval limit = { .tv_sec = 2 };
	struct {
		struct nlmsghdr h;
		struct genlmsghdr g;
		struct nlattr a;
		char name[8];
	} req = {
		.h = { .nlmsg_len = sizeof(req), .nlmsg_type = GENL_ID_CTRL,
		       .nlmsg_flags = NLM_F_REQUEST, .nlmsg_seq = 1 },
		.g = { .cmd = CTRL_CMD_GETFAMILY, .version = 1 },
		.a = { .nla_type = CTRL_ATTR_FAMILY_NAME,
		       .nla_len = NLA_HDRLEN + sizeof(req.name) },
		.name = "nl80211"
	};
	_Alignas(struct nlmsghdr) unsigned char buf[32768];
	struct attrs reply = {buf, sizeof(buf)}, val;
	const struct nlattr *a;
	int got_name = 0, err;
	uint16_t id = 0;

	if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit)) < 0)
		return -errno;
	err = query(fd, &req.h, CTRL_CMD_NEWFAMILY, &reply);
	if (err)
		return err;
	while ((a = next_attr(&reply, &val))) {
		if (a->nla_type == CTRL_ATTR_FAMILY_ID && val.size == sizeof(id))
			memcpy(&id, val.data, sizeof(id));
		if (a->nla_type == CTRL_ATTR_FAMILY_NAME && val.size == sizeof(req.name))
			got_name = !memcmp(val.data, req.name, sizeof(req.name));
	}
	if (reply.size || !got_name || id < GENL_MIN_ID || id > GENL_MAX_ID)
		return -EPROTO;
	printf("nl80211 OK, family=%u\n", id);
	req.h.nlmsg_len = NLMSG_LENGTH(GENL_HDRLEN);
	req.h.nlmsg_type = id;
	req.h.nlmsg_seq++;
	req.g.cmd = NL80211_CMD_GET_REG;
	reply = (struct attrs){buf, sizeof(buf)};
	err = query(fd, &req.h, NL80211_CMD_GET_REG, &reply);
	return err ? err : show_reg(reply);
}

int main(void)
{
	int fd = socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC, NETLINK_GENERIC);
	int wifi = fd < 0 ? -errno : check_wifi(fd);
	int bt = check_hci();

	if (fd >= 0)
		close(fd);
	if (wifi)
		fprintf(stderr, "nl80211: %s (%d)\n", strerror(-wifi), wifi);
	if (bt)
		fprintf(stderr, "HCI: %s (%d)\n", strerror(-bt), bt);
	return (wifi ? 1 : 0) | (bt ? 2 : 0);
}
