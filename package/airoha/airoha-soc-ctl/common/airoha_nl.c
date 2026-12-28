/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "airoha_nl.h"

#include <errno.h>
#include <linux/genetlink.h>
#include <linux/netlink.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef SOL_NETLINK
#define SOL_NETLINK 270
#endif
#ifndef NETLINK_EXT_ACK
#define NETLINK_EXT_ACK 11
#endif
#ifndef NLA_TYPE_MASK
#define NLA_TYPE_MASK 0x3fffU
#endif
#ifndef NLMSGERR_ATTR_MSG
#define NLMSGERR_ATTR_MSG 1
#endif

static void set_error(struct airoha_nl *nl, const char *fmt, ...)
{
	va_list ap;

	if (nl == NULL)
		return;
	va_start(ap, fmt);
	vsnprintf(nl->error, sizeof(nl->error), fmt, ap);
	va_end(ap);
}

void airoha_nl_seterror(struct airoha_nl *nl, const char *fmt, ...)
{
	va_list ap;

	if (nl == NULL)
		return;
	va_start(ap, fmt);
	vsnprintf(nl->error, sizeof(nl->error), fmt, ap);
	va_end(ap);
}

const char *airoha_nl_error(const struct airoha_nl *nl)
{
	return nl != NULL ? nl->error : "null netlink context";
}

static uint16_t get_le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t get_le64(const uint8_t *p)
{
	uint64_t value = 0;
	int i;

	for (i = 7; i >= 0; i--)
		value = (value << 8) | p[i];
	return value;
}

int airoha_nl_open(struct airoha_nl *nl)
{
	struct sockaddr_nl local;
	socklen_t local_len;
	int one = 1;
	int fd;

	if (nl == NULL)
		return -EINVAL;
	memset(nl, 0, sizeof(*nl));
	nl->fd = -1;
	fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
	if (fd < 0) {
		set_error(nl, "socket(AF_NETLINK): %s", strerror(errno));
		return -errno;
	}
	memset(&local, 0, sizeof(local));
	local.nl_family = AF_NETLINK;
	if (bind(fd, (struct sockaddr *)&local, sizeof(local)) < 0) {
		set_error(nl, "bind(AF_NETLINK): %s", strerror(errno));
		close(fd);
		return -errno;
	}
	local_len = sizeof(local);
	if (getsockname(fd, (struct sockaddr *)&local, &local_len) < 0) {
		set_error(nl, "getsockname(AF_NETLINK): %s", strerror(errno));
		close(fd);
		return -errno;
	}
	if (setsockopt(fd, SOL_NETLINK, NETLINK_EXT_ACK, &one, sizeof(one)) < 0)
		one = 0;
#ifdef NETLINK_CAP_ACK
	if (setsockopt(fd, SOL_NETLINK, NETLINK_CAP_ACK, &one, sizeof(one)) < 0)
		one = 0;
#endif
	nl->fd = fd;
	nl->pid = local.nl_pid;
	nl->seq = 1;
	nl->error[0] = '\0';
	return 0;
}

void airoha_nl_close(struct airoha_nl *nl)
{
	if (nl != NULL && nl->fd >= 0) {
		close(nl->fd);
		nl->fd = -1;
	}
}

void airoha_nl_msg_init(struct airoha_nl_msg *msg, uint16_t family, uint8_t cmd,
			uint8_t version, uint16_t flags)
{
	struct nlmsghdr *nlh;
	struct genlmsghdr *gh;

	memset(msg, 0, sizeof(*msg));
	nlh = (struct nlmsghdr *)msg->buf;
	gh = (struct genlmsghdr *)(msg->buf + NLMSG_HDRLEN);
	nlh->nlmsg_len = NLMSG_HDRLEN + GENL_HDRLEN;
	nlh->nlmsg_type = family;
	nlh->nlmsg_flags = NLM_F_REQUEST | flags;
	nlh->nlmsg_seq = 0;
	nlh->nlmsg_pid = 0;
	gh->cmd = cmd;
	gh->version = version;
	gh->reserved = 0;
	msg->len = nlh->nlmsg_len;
	msg->family = family;
	msg->cmd = cmd;
	msg->version = version;
	msg->flags = flags;
}

int airoha_nl_put(struct airoha_nl_msg *msg, uint16_t type, const void *data, size_t len)
{
	struct nlmsghdr *nlh;
	struct nlattr *na;
	size_t attr_len;
	size_t total;
	size_t padded;

	if (msg == NULL || (len != 0 && data == NULL))
		return -EINVAL;
	attr_len = 4 + len;
	if (attr_len > 0xffffU)
		return -EMSGSIZE;
	total = NLA_ALIGN(attr_len);
	if (msg->len + total > sizeof(msg->buf)) {
		return -EMSGSIZE;
	}
	na = (struct nlattr *)(msg->buf + msg->len);
	na->nla_len = (uint16_t)attr_len;
	na->nla_type = type;
	if (len != 0)
		memcpy(msg->buf + msg->len + 4, data, len);
	padded = total - attr_len;
	if (padded != 0)
		memset(msg->buf + msg->len + attr_len, 0, padded);
	msg->len += total;
	nlh = (struct nlmsghdr *)msg->buf;
	nlh->nlmsg_len = (uint32_t)msg->len;
	return 0;
}

int airoha_nl_put_u8(struct airoha_nl_msg *msg, uint16_t type, uint8_t value)
{
	return airoha_nl_put(msg, type, &value, sizeof(value));
}

int airoha_nl_put_u16(struct airoha_nl_msg *msg, uint16_t type, uint16_t value)
{
	uint8_t raw[2] = { (uint8_t)(value & 0xffU), (uint8_t)(value >> 8) };

	return airoha_nl_put(msg, type, raw, sizeof(raw));
}

int airoha_nl_put_u32(struct airoha_nl_msg *msg, uint16_t type, uint32_t value)
{
	uint8_t raw[4] = {
		(uint8_t)(value & 0xffU),
		(uint8_t)((value >> 8) & 0xffU),
		(uint8_t)((value >> 16) & 0xffU),
		(uint8_t)((value >> 24) & 0xffU),
	};

	return airoha_nl_put(msg, type, raw, sizeof(raw));
}

int airoha_nl_put_u64(struct airoha_nl_msg *msg, uint16_t type, uint64_t value)
{
	uint8_t raw[8];
	unsigned int i;

	for (i = 0; i < 8; i++)
		raw[i] = (uint8_t)((value >> (8U * i)) & 0xffU);
	return airoha_nl_put(msg, type, raw, sizeof(raw));
}

int airoha_nl_put_string(struct airoha_nl_msg *msg, uint16_t type, const char *value)
{
	size_t len;

	if (value == NULL)
		value = "";
	len = strlen(value) + 1;
	return airoha_nl_put(msg, type, value, len);
}

int airoha_nl_attr_first(const uint8_t *attrs, size_t len, struct airoha_nl_attr *attr,
			 size_t *offset)
{
	if (offset == NULL || attr == NULL)
		return -EINVAL;
	*offset = 0;
	return airoha_nl_attr_next(attrs, len, attr, offset);
}

int airoha_nl_attr_next(const uint8_t *attrs, size_t len, struct airoha_nl_attr *attr,
			size_t *offset)
{
	size_t pos;
	uint16_t alen;
	uint16_t type;
	size_t aligned;

	if (attrs == NULL || attr == NULL || offset == NULL)
		return -EINVAL;
	pos = *offset;
	if (pos == len)
		return 0;
	if (pos + 4 > len)
		return -EPROTO;
	alen = get_le16(attrs + pos);
	type = get_le16(attrs + pos + 2);
	if (alen < 4 || pos + alen > len)
		return -EPROTO;
	aligned = NLA_ALIGN(alen);
	if (pos + aligned > len)
		return -EPROTO;
	attr->type = (uint16_t)(type & NLA_TYPE_MASK);
	attr->data = attrs + pos + 4;
	attr->len = (size_t)(alen - 4);
	*offset = pos + aligned;
	return 1;
}

int airoha_nl_attr_find(const uint8_t *attrs, size_t len, uint16_t type,
			struct airoha_nl_attr *out)
{
	struct airoha_nl_attr attr;
	size_t offset = 0;
	int rc;

	for (;;) {
		rc = airoha_nl_attr_next(attrs, len, &attr, &offset);
		if (rc <= 0)
			return rc;
		if (attr.type == type) {
			if (out != NULL)
				*out = attr;
			return 1;
		}
	}
}

int airoha_nl_attr_get_u8(const struct airoha_nl_attr *attr, uint8_t *value)
{
	if (attr == NULL || value == NULL || attr->len != 1)
		return -EPROTO;
	*value = attr->data[0];
	return 0;
}

int airoha_nl_attr_get_u16(const struct airoha_nl_attr *attr, uint16_t *value)
{
	if (attr == NULL || value == NULL || attr->len != 2)
		return -EPROTO;
	*value = get_le16(attr->data);
	return 0;
}

int airoha_nl_attr_get_u32(const struct airoha_nl_attr *attr, uint32_t *value)
{
	if (attr == NULL || value == NULL || attr->len != 4)
		return -EPROTO;
	*value = get_le32(attr->data);
	return 0;
}

int airoha_nl_attr_get_u64(const struct airoha_nl_attr *attr, uint64_t *value)
{
	if (attr == NULL || value == NULL || attr->len != 8)
		return -EPROTO;
	*value = get_le64(attr->data);
	return 0;
}

int airoha_nl_attr_get_string(const struct airoha_nl_attr *attr, char *out, size_t cap)
{
	size_t len;

	if (attr == NULL || out == NULL || cap == 0)
		return -EINVAL;
	len = attr->len;
	while (len > 0 && attr->data[len - 1] == '\0')
		len--;
	if (len >= cap)
		len = cap - 1;
	if (len != 0)
		memcpy(out, attr->data, len);
	out[len] = '\0';
	return 0;
}

static int send_message(struct airoha_nl *nl, const uint8_t *buf, size_t len)
{
	struct sockaddr_nl kernel;
	ssize_t sent;

	memset(&kernel, 0, sizeof(kernel));
	kernel.nl_family = AF_NETLINK;
	sent = sendto(nl->fd, buf, len, 0, (struct sockaddr *)&kernel, sizeof(kernel));
	if (sent < 0) {
		set_error(nl, "sendto(AF_NETLINK): %s", strerror(errno));
		return -errno;
	}
	if ((size_t)sent != len) {
		set_error(nl, "short netlink send");
		return -EIO;
	}
	return 0;
}

static void parse_extack(struct airoha_nl *nl, const uint8_t *payload, size_t len,
			 uint16_t flags, int code, char *text, size_t text_cap)
{
	size_t pos = 20;

	if (payload == NULL || text == NULL || text_cap == 0)
		return;
	text[0] = '\0';
#ifdef NLM_F_CAPPED
	if (!(flags & NLM_F_CAPPED) && len >= 8) {
		uint32_t orig_len = get_le32(payload + 4);

		if (orig_len >= NLMSG_HDRLEN && 4U + NLMSG_ALIGN(orig_len) <= len)
			pos = 4U + NLMSG_ALIGN(orig_len);
	}
#else
	(void)flags;
#endif
	while (pos + 4 <= len) {
		uint16_t alen = get_le16(payload + pos);
		uint16_t atype = get_le16(payload + pos + 2) & NLA_TYPE_MASK;
		size_t copy;

		if (alen < 4 || pos + alen > len)
			break;
		if (atype == NLMSGERR_ATTR_MSG) {
			copy = alen - 4;
			if (copy >= text_cap)
				copy = text_cap - 1;
			memcpy(text, payload + pos + 4, copy);
			text[copy] = '\0';
			break;
		}
		pos += NLA_ALIGN(alen);
	}
	if (text[0] == '\0')
		snprintf(text, text_cap, "%s", strerror(code < 0 ? -code : code));
	if (nl != NULL)
		set_error(nl, "netlink error %d: %s", code, text);
}

int airoha_nl_transact(struct airoha_nl *nl, struct airoha_nl_msg *msg,
		       airoha_nl_msg_cb cb, void *ctx)
{
	struct nlmsghdr *nlh;
	uint8_t buf[AIROHA_NL_MAX_MSG];
	uint32_t seq;

	if (nl == NULL || nl->fd < 0 || msg == NULL)
		return -EINVAL;
	seq = nl->seq++;
	if (nl->seq == 0)
		nl->seq = 1;
	msg->seq = seq;
	nlh = (struct nlmsghdr *)msg->buf;
	nlh->nlmsg_seq = seq;
	nlh->nlmsg_pid = 0;
	nlh->nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | (msg->flags & ~NLM_F_REQUEST);
	nlh->nlmsg_len = (uint32_t)msg->len;
	if (send_message(nl, msg->buf, msg->len) < 0)
		return -EIO;
	for (;;) {
		ssize_t got = recv(nl->fd, buf, sizeof(buf), 0);
		size_t offset = 0;
		int done = 0;

		if (got < 0) {
			if (errno == EINTR)
				continue;
			set_error(nl, "recv(AF_NETLINK): %s", strerror(errno));
			return -errno;
		}
		while (offset + NLMSG_HDRLEN <= (size_t)got) {
			struct nlmsghdr hdr;
			const uint8_t *payload;
			size_t payload_len;

			memcpy(&hdr, buf + offset, sizeof(hdr));
			if (hdr.nlmsg_len < NLMSG_HDRLEN ||
			    offset + hdr.nlmsg_len > (size_t)got) {
				set_error(nl, "malformed netlink message");
				return -EPROTO;
			}
			payload = buf + offset + NLMSG_HDRLEN;
			payload_len = hdr.nlmsg_len - NLMSG_HDRLEN;
			if (hdr.nlmsg_seq != seq) {
				offset += NLMSG_ALIGN(hdr.nlmsg_len);
				continue;
			}
			if (hdr.nlmsg_type == NLMSG_ERROR) {
				int32_t code;
				char text[180];

				if (payload_len < 4) {
					set_error(nl, "short NLMSG_ERROR");
					return -EPROTO;
				}
				code = (int32_t)get_le32(payload);
				if (code == 0) {
					done = 1;
				} else {
					parse_extack(nl, payload, payload_len, hdr.nlmsg_flags,
						     code, text, sizeof(text));
					return code;
				}
			} else if (hdr.nlmsg_type == NLMSG_DONE) {
				done = 1;
			} else if (hdr.nlmsg_type >= GENL_ID_CTRL) {
				const struct genlmsghdr *gh;
				int rc;

				if (payload_len < GENL_HDRLEN) {
					set_error(nl, "short generic-netlink header");
					return -EPROTO;
				}
				gh = (const struct genlmsghdr *)payload;
				if (cb != NULL) {
					rc = cb(nl, gh->cmd, gh->version,
						payload + GENL_HDRLEN,
						payload_len - GENL_HDRLEN, ctx);
					if (rc != 0)
						return rc < 0 ? rc : -EIO;
				}
			}
			offset += NLMSG_ALIGN(hdr.nlmsg_len);
		}
		if (done)
			break;
	}
	return 0;
}

int airoha_nl_recv_dispatch(struct airoha_nl *nl, int timeout_ms,
			    airoha_nl_msg_cb cb, void *ctx, int *dispatched)
{
	struct pollfd pfd;
	uint8_t buf[AIROHA_NL_MAX_MSG];
	ssize_t got;
	size_t offset = 0;
	int rc;

	if (dispatched != NULL)
		*dispatched = 0;
	if (nl == NULL || nl->fd < 0)
		return -EINVAL;
	pfd.fd = nl->fd;
	pfd.events = POLLIN;
	pfd.revents = 0;
	do {
		rc = poll(&pfd, 1, timeout_ms);
	} while (rc < 0 && errno == EINTR);
	if (rc < 0) {
		set_error(nl, "poll(AF_NETLINK): %s", strerror(errno));
		return -errno;
	}
	if (rc == 0)
		return 0;
	got = recv(nl->fd, buf, sizeof(buf), 0);
	if (got < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			return 0;
		set_error(nl, "recv(AF_NETLINK): %s", strerror(errno));
		return -errno;
	}
	while (offset + NLMSG_HDRLEN <= (size_t)got) {
		struct nlmsghdr hdr;
		const uint8_t *payload;
		size_t payload_len;

		memcpy(&hdr, buf + offset, sizeof(hdr));
		if (hdr.nlmsg_len < NLMSG_HDRLEN || offset + hdr.nlmsg_len > (size_t)got)
			break;
		payload = buf + offset + NLMSG_HDRLEN;
		payload_len = hdr.nlmsg_len - NLMSG_HDRLEN;
		if (hdr.nlmsg_type >= GENL_ID_CTRL && payload_len >= GENL_HDRLEN && cb != NULL) {
			const struct genlmsghdr *gh = (const struct genlmsghdr *)payload;

			rc = cb(nl, gh->cmd, gh->version, payload + GENL_HDRLEN,
				payload_len - GENL_HDRLEN, ctx);
			if (rc != 0)
				return rc < 0 ? rc : -EIO;
			if (dispatched != NULL)
				(*dispatched)++;
		}
		offset += NLMSG_ALIGN(hdr.nlmsg_len);
	}
	return 0;
}

struct family_ctx {
	uint16_t *id;
	int found;
};

static int family_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		     const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct family_ctx *fc = ctx;
	struct airoha_nl_attr attr;
	int rc;

	(void)cmd;
	(void)version;
	rc = airoha_nl_attr_find(attrs, attrs_len, CTRL_ATTR_FAMILY_ID, &attr);
	if (rc < 0) {
		airoha_nl_seterror(nl, "malformed family reply");
		return rc;
	}
	if (rc == 0)
		return 0;
	rc = airoha_nl_attr_get_u16(&attr, fc->id);
	if (rc < 0) {
		airoha_nl_seterror(nl, "invalid CTRL_ATTR_FAMILY_ID");
		return rc;
	}
	fc->found = 1;
	return 0;
}

int airoha_nl_resolve_family(struct airoha_nl *nl, const char *name, uint16_t *family_id)
{
	struct airoha_nl_msg msg;
	struct family_ctx ctx;
	int rc;

	if (nl == NULL || name == NULL || family_id == NULL)
		return -EINVAL;
	ctx.id = family_id;
	ctx.found = 0;
	airoha_nl_msg_init(&msg, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 2, 0);
	rc = airoha_nl_put_string(&msg, CTRL_ATTR_FAMILY_NAME, name);
	if (rc < 0)
		return rc;
	rc = airoha_nl_transact(nl, &msg, family_cb, &ctx);
	if (rc < 0)
		return rc;
	if (!ctx.found) {
		set_error(nl, "generic-netlink family %s not found", name);
		return -ENOENT;
	}
	return 0;
}

struct group_ctx {
	const char *name;
	uint32_t *group_id;
	int found;
};

static int group_cb(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
		    const uint8_t *attrs, size_t attrs_len, void *ctx)
{
	struct group_ctx *gc = ctx;
	struct airoha_nl_attr groups_attr;
	struct airoha_nl_attr group;
	size_t groups_offset = 0;
	int rc;

	(void)cmd;
	(void)version;
	rc = airoha_nl_attr_find(attrs, attrs_len, CTRL_ATTR_MCAST_GROUPS, &groups_attr);
	if (rc <= 0)
		return rc;
	rc = airoha_nl_attr_first(groups_attr.data, groups_attr.len, &group, &groups_offset);
	while (rc > 0) {
		struct airoha_nl_attr name_attr;
		struct airoha_nl_attr id_attr;
		char name[64];

		if (airoha_nl_attr_find(group.data, group.len, CTRL_ATTR_MCAST_GRP_NAME,
					&name_attr) == 1 &&
		    airoha_nl_attr_find(group.data, group.len, CTRL_ATTR_MCAST_GRP_ID,
					&id_attr) == 1) {
			if (airoha_nl_attr_get_string(&name_attr, name, sizeof(name)) == 0 &&
			    strcmp(name, gc->name) == 0) {
				if (airoha_nl_attr_get_u32(&id_attr, gc->group_id) == 0) {
					gc->found = 1;
					return 0;
				}
			}
		}
		rc = airoha_nl_attr_next(groups_attr.data, groups_attr.len, &group,
					 &groups_offset);
	}
	if (rc < 0)
		airoha_nl_seterror(nl, "malformed multicast group reply");
	return rc < 0 ? rc : 0;
}

int airoha_nl_resolve_group(struct airoha_nl *nl, const char *family,
			    const char *group, uint32_t *group_id)
{
	struct airoha_nl_msg msg;
	struct group_ctx ctx;
	int rc;

	if (nl == NULL || family == NULL || group == NULL || group_id == NULL)
		return -EINVAL;
	ctx.name = group;
	ctx.group_id = group_id;
	ctx.found = 0;
	airoha_nl_msg_init(&msg, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 2, 0);
	rc = airoha_nl_put_string(&msg, CTRL_ATTR_FAMILY_NAME, family);
	if (rc < 0)
		return rc;
	rc = airoha_nl_transact(nl, &msg, group_cb, &ctx);
	if (rc < 0)
		return rc;
	if (!ctx.found) {
		set_error(nl, "multicast group %s:%s not found", family, group);
		return -ENOENT;
	}
	return 0;
}

int airoha_nl_join_group(struct airoha_nl *nl, uint32_t group_id)
{
	int gid;

	if (nl == NULL || nl->fd < 0)
		return -EINVAL;
	gid = (int)group_id;
	if (setsockopt(nl->fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &gid, sizeof(gid)) < 0) {
		set_error(nl, "NETLINK_ADD_MEMBERSHIP(%u): %s", group_id, strerror(errno));
		return -errno;
	}
	return 0;
}

int airoha_nl_wait(struct airoha_nl *nl, int timeout_ms)
{
	struct pollfd pfd;
	int rc;

	if (nl == NULL || nl->fd < 0)
		return -EINVAL;
	pfd.fd = nl->fd;
	pfd.events = POLLIN;
	pfd.revents = 0;
	do {
		rc = poll(&pfd, 1, timeout_ms);
	} while (rc < 0 && errno == EINTR);
	if (rc < 0) {
		set_error(nl, "poll: %s", strerror(errno));
		return -errno;
	}
	return rc > 0 ? 1 : 0;
}
