/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AIROHA_NL_H
#define AIROHA_NL_H

#include <stddef.h>
#include <stdint.h>

#define AIROHA_NL_MAX_MSG 8192U

struct airoha_nl {
	int fd;
	uint32_t seq;
	uint32_t pid;
	char error[256];
};

struct airoha_nl_msg {
	_Alignas(8) uint8_t buf[AIROHA_NL_MAX_MSG];
	size_t len;
	uint32_t seq;
	uint16_t family;
	uint16_t flags;
	uint8_t cmd;
	uint8_t version;
};

struct airoha_nl_attr {
	uint16_t type;
	const uint8_t *data;
	size_t len;
};

/*
 * Callback for each generic-netlink data reply.  Return 0 to continue, or a
 * non-zero value to abort the transaction (the callback should set an error
 * with airoha_nl_seterror()).
 */
typedef int (*airoha_nl_msg_cb)(struct airoha_nl *nl, uint8_t cmd, uint8_t version,
				const uint8_t *attrs, size_t attrs_len, void *ctx);

int airoha_nl_open(struct airoha_nl *nl);
void airoha_nl_close(struct airoha_nl *nl);
const char *airoha_nl_error(const struct airoha_nl *nl);
void airoha_nl_seterror(struct airoha_nl *nl, const char *fmt, ...)
	__attribute__((format(printf, 2, 3)));

int airoha_nl_resolve_family(struct airoha_nl *nl, const char *name, uint16_t *family_id);
int airoha_nl_resolve_group(struct airoha_nl *nl, const char *family,
			    const char *group, uint32_t *group_id);
int airoha_nl_join_group(struct airoha_nl *nl, uint32_t group_id);
int airoha_nl_wait(struct airoha_nl *nl, int timeout_ms);

void airoha_nl_msg_init(struct airoha_nl_msg *msg, uint16_t family, uint8_t cmd,
			uint8_t version, uint16_t flags);
int airoha_nl_put(struct airoha_nl_msg *msg, uint16_t type, const void *data, size_t len);
int airoha_nl_put_u8(struct airoha_nl_msg *msg, uint16_t type, uint8_t value);
int airoha_nl_put_u16(struct airoha_nl_msg *msg, uint16_t type, uint16_t value);
int airoha_nl_put_u32(struct airoha_nl_msg *msg, uint16_t type, uint32_t value);
int airoha_nl_put_u64(struct airoha_nl_msg *msg, uint16_t type, uint64_t value);
int airoha_nl_put_string(struct airoha_nl_msg *msg, uint16_t type, const char *value);

int airoha_nl_transact(struct airoha_nl *nl, struct airoha_nl_msg *msg,
		       airoha_nl_msg_cb cb, void *ctx);
int airoha_nl_recv_dispatch(struct airoha_nl *nl, int timeout_ms,
			    airoha_nl_msg_cb cb, void *ctx, int *dispatched);

int airoha_nl_attr_first(const uint8_t *attrs, size_t len, struct airoha_nl_attr *attr,
			 size_t *offset);
int airoha_nl_attr_next(const uint8_t *attrs, size_t len, struct airoha_nl_attr *attr,
			size_t *offset);
int airoha_nl_attr_find(const uint8_t *attrs, size_t len, uint16_t type,
			struct airoha_nl_attr *out);
int airoha_nl_attr_get_u8(const struct airoha_nl_attr *attr, uint8_t *value);
int airoha_nl_attr_get_u16(const struct airoha_nl_attr *attr, uint16_t *value);
int airoha_nl_attr_get_u32(const struct airoha_nl_attr *attr, uint32_t *value);
int airoha_nl_attr_get_u64(const struct airoha_nl_attr *attr, uint64_t *value);
int airoha_nl_attr_get_string(const struct airoha_nl_attr *attr, char *out, size_t cap);

#endif /* AIROHA_NL_H */
