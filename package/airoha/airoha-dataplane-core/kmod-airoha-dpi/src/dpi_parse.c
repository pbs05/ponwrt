// SPDX-License-Identifier: GPL-2.0-only
#include <linux/ctype.h>
#include <linux/jhash.h>
#include <linux/string.h>
#include <linux/unaligned.h>
#include <linux/in.h>
#include <linux/in6.h>
#include <crypto/aes.h>
#include <crypto/sha2.h>
#include "airoha-dpi.h"

u32 dpi_domain_hash(const char *s, size_t len)
{
	return jhash(s, (u32)len, 0x4149524fU);
}

static bool ipv4_prefix_match(__be32 addr, __be32 net, u8 prefix_len)
{
	u32 mask;

	if (prefix_len == 0)
		return true;
	if (prefix_len >= 32)
		return addr == net;
	mask = ~((1U << (32 - prefix_len)) - 1U);
	return (ntohl(addr) & mask) == (ntohl(net) & mask);
}

static bool ipv6_prefix_match(const struct in6_addr *a,
			      const struct in6_addr *b, u8 prefix_len)
{
	u8 full, rem;

	if (prefix_len == 0)
		return true;
	if (prefix_len > 128)
		prefix_len = 128;
	full = prefix_len / 8;
	rem = prefix_len % 8;
	if (full && memcmp(a->s6_addr, b->s6_addr, full) != 0)
		return false;
	if (rem) {
		u8 mask = (u8)(0xffU << (8 - rem));

		if ((a->s6_addr[full] & mask) != (b->s6_addr[full] & mask))
			return false;
	}
	return true;
}

bool dpi_is_exempt_rcu(const struct dpi_ruleset *rs,
		       const struct dpi_tuple_key *key)
{
	u32 i;

	if (!rs || !rs->n_exempts)
		return false;

	for (i = 0; i < rs->n_exempts; i++) {
		const struct dpi_exempt_rule *ex = &rs->exempts[i];

		if (ex->family != key->family)
			continue;
		if (key->family == AF_INET) {
			if (ipv4_prefix_match(key->ip.v4.src, ex->addr.v4, ex->prefix_len) ||
			    ipv4_prefix_match(key->ip.v4.dst, ex->addr.v4, ex->prefix_len))
				return true;
		} else if (key->family == AF_INET6) {
			if (ipv6_prefix_match(&key->ip.v6.src, &ex->addr.v6, ex->prefix_len) ||
			    ipv6_prefix_match(&key->ip.v6.dst, &ex->addr.v6, ex->prefix_len))
				return true;
		}
	}
	return false;
}

bool dpi_dom_rule_is_blocked(const struct dpi_ruleset *rs,
			     const struct dpi_dom_rule *r)
{
	if (!r)
		return false;
	if (r->blocked)
		return true;
	return rs && r->audit_grp > 0 && r->audit_grp <= DPI_AUDIT_GRP_MAX &&
	       !!(rs->block_grp_mask & BIT(r->audit_grp));
}

static const struct dpi_dom_rule *dpi_lookup_domain_exact(const struct dpi_ruleset *rs,
							  const char *host, size_t len)
{
	u32 h = dpi_domain_hash(host, len);
	u32 bkt = h & (DPI_DOM_HASH_BUCKETS - 1);
	const struct dpi_dom_rule *r, *best = NULL;

	/* Prefer blocked exact rule (bdom or bgrp) over non-blocked regardless of order */
	hlist_for_each_entry(r, &rs->dom_ht[bkt], hnode) {
		if (r->hash == h && r->dom_len == len &&
		    memcmp(r->domain, host, len) == 0) {
			if (dpi_dom_rule_is_blocked(rs, r))
				return r;
			if (!best)
				best = r;
		}
	}
	return best;
}

/* Match exact host and parent suffixes (e.g. a.b.douyinvod.com -> douyinvod.com).
 * When any bdom or bgrp block rule is active, keep walking parent suffixes so a
 * blocked parent domain always overrides a more-specific non-blocked subdomain.
 */
const struct dpi_dom_rule *dpi_lookup_domain_suffix(const struct dpi_ruleset *rs,
						    const char *host, size_t len)
{
	const struct dpi_dom_rule *best = NULL;
	const char *p = host;
	size_t rem = len;
	int depth = 0;
	bool check_blocks;

	if (!rs || !rs->n_doms || len < 3 || len >= DPI_HOST_LEN)
		return NULL;

	check_blocks = (rs->n_blocked_doms > 0 || rs->block_grp_mask != 0);
	while (rem >= 3 && depth < 64) {
		const struct dpi_dom_rule *r = dpi_lookup_domain_exact(rs, p, rem);
		const char *dot;

		if (r) {
			if (dpi_dom_rule_is_blocked(rs, r) || !check_blocks)
				return r;
			if (!best)
				best = r;
		}
		dot = memchr(p, '.', rem);
		if (!dot)
			break;
		rem -= (size_t)(dot - p) + 1;
		p = dot + 1;
		depth++;
	}
	return best;
}

/* Copy and lowercase hostname, rejecting non-DNS characters. */
static size_t dpi_copy_clean_host(char *dst, size_t dst_cap,
				  const u8 *src, size_t src_len)
{
	char tmp[DPI_HOST_LEN];
	size_t i, out = 0, cap;

	if (!dst || dst_cap == 0)
		return 0;
	dst[0] = '\0';

	cap = min_t(size_t, dst_cap, sizeof(tmp));
	if (src_len == 0 || src_len >= cap)
		return 0;

	for (i = 0; i < src_len; i++) {
		u8 c = src[i];

		if (c == ':' || c == '\r' || c == '\n' || c == ' ' || c == '\t')
			break;
		if (c >= 'A' && c <= 'Z')
			c = (u8)(c + ('a' - 'A'));
		if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
		      c == '.' || c == '-' || c == '_'))
			return 0;
		tmp[out++] = (char)c;
	}
	while (out > 0 && tmp[out - 1] == '.')
		out--;
	if (out < 3 || !memchr(tmp, '.', out))
		return 0;
	memcpy(dst, tmp, out);
	dst[out] = '\0';
	return out;
}

/* Parse TLS ClientHello handshake (starting at HandshakeType 0x01, no record hdr). */
static size_t dpi_extract_clienthello_sni(const u8 *hs, size_t len,
					  char *out, size_t out_cap)
{
	size_t pos;
	u16 cs_len, ext_total, ext_end;
	u8 sid_len, comp_len;

	/* 4-byte Handshake header + 2B version + 32B random = 38 bytes */
	if (len < 39)
		return 0;
	if (hs[0] != 0x01) /* HandshakeType: ClientHello */
		return 0;
	if (hs[4] != 0x03 || hs[5] > 0x04)
		return 0;

	pos = 4 + 2 + 32; /* 38: session_id_len */
	if (pos >= len)
		return 0;
	sid_len = hs[pos++];
	if (pos + sid_len + 2 > len)
		return 0;
	pos += sid_len;

	cs_len = get_unaligned_be16(hs + pos);
	pos += 2;
	if (pos + cs_len + 1 > len)
		return 0;
	pos += cs_len;

	comp_len = hs[pos++];
	if (pos + comp_len + 2 > len)
		return 0;
	pos += comp_len;

	ext_total = get_unaligned_be16(hs + pos);
	pos += 2;
	ext_end = (u16)min_t(size_t, len, pos + ext_total);

	while (pos + 4 <= ext_end) {
		u16 etype = get_unaligned_be16(hs + pos);
		u16 elen = get_unaligned_be16(hs + pos + 2);

		pos += 4;
		if (pos + elen > ext_end)
			break;

		if (etype == 0x0000 && elen >= 5) {
			u16 list_len = get_unaligned_be16(hs + pos);
			u8 name_type = hs[pos + 2];
			u16 name_len = get_unaligned_be16(hs + pos + 3);

			if (name_type == 0x00 && list_len >= name_len + 3 &&
			    5U + name_len <= elen)
				return dpi_copy_clean_host(out, out_cap,
							   hs + pos + 5, name_len);
			return 0;
		}
		pos += elen;
	}
	return 0;
}

/* Parse TCP TLS record wrapping ClientHello SNI extension. */
static size_t dpi_extract_tls_sni(const u8 *data, size_t len,
				  char *out, size_t out_cap)
{
	u16 rec_len;

	if (len < 44)
		return 0;
	if (data[0] != 0x16 || data[1] != 0x03 || data[2] > 0x04)
		return 0;
	rec_len = get_unaligned_be16(data + 3);
	if (rec_len < 39)
		return 0;
	return dpi_extract_clienthello_sni(data + 5,
					   min_t(size_t, len - 5, rec_len),
					   out, out_cap);
}

/* ---------------------------------------------------------------------- */
/* RFC 9001 QUIC v1 (0x00000001) & v2 (0x6b3343cf) Initial SNI extractor  */
/* Zero heap allocations; uses kernel CONFIG_CRYPTO_LIB_AES / SHA256.     */
/* ---------------------------------------------------------------------- */

static void dpi_hmac_sha256(const u8 *key, size_t klen,
			    const u8 *msg, size_t mlen,
			    u8 out[SHA256_DIGEST_SIZE])
{
	u8 k_pad[SHA256_BLOCK_SIZE];
	u8 ipad[SHA256_BLOCK_SIZE];
	u8 opad[SHA256_BLOCK_SIZE];
	u8 inner[SHA256_DIGEST_SIZE];
	struct sha256_ctx s;
	size_t i;

	memset(k_pad, 0, sizeof(k_pad));
	if (klen > SHA256_BLOCK_SIZE) {
		sha256(key, klen, k_pad);
	} else if (klen > 0) {
		memcpy(k_pad, key, klen);
	}
	for (i = 0; i < SHA256_BLOCK_SIZE; i++) {
		ipad[i] = k_pad[i] ^ 0x36;
		opad[i] = k_pad[i] ^ 0x5c;
	}

	sha256_init(&s);
	sha256_update(&s, ipad, sizeof(ipad));
	if (mlen > 0)
		sha256_update(&s, msg, mlen);
	sha256_final(&s, inner);

	sha256_init(&s);
	sha256_update(&s, opad, sizeof(opad));
	sha256_update(&s, inner, sizeof(inner));
	sha256_final(&s, out);
}

static void dpi_hkdf_expand_label(const u8 secret[SHA256_DIGEST_SIZE],
				  const char *label, u8 *out, size_t out_len)
{
	u8 info[64];
	u8 digest[SHA256_DIGEST_SIZE];
	size_t llen = strlen(label);
	size_t pos = 0;

	if (out_len > SHA256_DIGEST_SIZE || llen > 32)
		return;

	put_unaligned_be16((u16)out_len, info + pos);
	pos += 2;
	info[pos++] = (u8)(6 + llen);
	memcpy(info + pos, "tls13 ", 6);
	pos += 6;
	memcpy(info + pos, label, llen);
	pos += llen;
	info[pos++] = 0; /* empty context */
	info[pos++] = 1; /* HKDF counter byte 0x01 */

	dpi_hmac_sha256(secret, SHA256_DIGEST_SIZE, info, pos, digest);
	memcpy(out, digest, out_len);
}

static bool dpi_quic_varint(const u8 *d, size_t len, size_t *pos, u64 *val)
{
	u8 b0, enc;

	if (*pos >= len)
		return false;
	b0 = d[*pos];
	enc = b0 >> 6;
	if (enc == 0) {
		*val = b0 & 0x3fU;
		*pos += 1;
		return true;
	}
	if (enc == 1) {
		if (*pos + 2 > len)
			return false;
		*val = get_unaligned_be16(d + *pos) & 0x3fffU;
		*pos += 2;
		return true;
	}
	if (enc == 2) {
		if (*pos + 4 > len)
			return false;
		*val = get_unaligned_be32(d + *pos) & 0x3fffffffU;
		*pos += 4;
		return true;
	}
	if (*pos + 8 > len)
		return false;
	*val = get_unaligned_be64(d + *pos) & 0x3fffffffffffffffULL;
	*pos += 8;
	return true;
}

static size_t dpi_extract_quic_sni(const u8 *pkt, size_t len,
				   u8 *work, size_t work_cap,
				   char *out, size_t out_cap)
{
	static const u8 quic_v1_salt[20] = {
		0x38, 0x76, 0x2c, 0xf7, 0xf5, 0x59, 0x34, 0xb3, 0x4d, 0x17,
		0x9a, 0xe6, 0xa4, 0xc8, 0x0c, 0xad, 0xcc, 0xbb, 0x7f, 0x0a
	};
	static const u8 quic_v2_salt[20] = {
		0x0d, 0xed, 0xe3, 0xde, 0xf7, 0x00, 0xa6, 0xdb, 0x81, 0x93,
		0x81, 0xbe, 0x6e, 0x26, 0x9d, 0xcb, 0xf9, 0xbd, 0x2e, 0xd9
	};
	u32 ver;
	bool is_v2 = false;
	u8 dcid_len, scid_len, first_byte, pn_len;
	const u8 *dcid;
	size_t pos, pn_off, pay_off, ct_len, dec_len, i;
	u64 tok_len = 0, qlen = 0;
	u8 init_sec[SHA256_DIGEST_SIZE];
	u8 cli_sec[SHA256_DIGEST_SIZE];
	u8 key[16], iv[12], hp[16], mask[16], ctr[16], ks[16];
	struct crypto_aes_ctx aes_ctx;
	u32 pn = 0;

	if (!work || work_cap < 128 || len < 64)
		return 0;
	/* Must be Long Header (bit7=1) with Fixed Bit (bit6=1) */
	if ((pkt[0] & 0xc0U) != 0xc0U)
		return 0;

	ver = get_unaligned_be32(pkt + 1);
	if (ver == 0x00000001U) {
		if ((pkt[0] & 0x30U) != 0x00U) /* v1 Initial = type 0 */
			return 0;
	} else if (ver == 0x6b3343cfU) {
		if ((pkt[0] & 0x30U) != 0x10U) /* v2 Initial = type 1 */
			return 0;
		is_v2 = true;
	} else {
		return 0;
	}

	pos = 5;
	dcid_len = pkt[pos++];
	if (dcid_len == 0 || dcid_len > 20 || pos + dcid_len + 1 > len)
		return 0;
	dcid = pkt + pos;
	pos += dcid_len;

	scid_len = pkt[pos++];
	if (scid_len > 20 || pos + scid_len >= len)
		return 0;
	pos += scid_len;

	if (!dpi_quic_varint(pkt, len, &pos, &tok_len) ||
	    tok_len > len - pos)
		return 0;
	pos += (size_t)tok_len;

	if (!dpi_quic_varint(pkt, len, &pos, &qlen) || qlen < 24)
		return 0;
	pn_off = pos;
	if (pn_off + 20 > len)
		return 0;

	/* Derive RFC 9001 Client Initial keys */
	dpi_hmac_sha256(is_v2 ? quic_v2_salt : quic_v1_salt, 20,
			dcid, dcid_len, init_sec);
	dpi_hkdf_expand_label(init_sec, "client in", cli_sec, sizeof(cli_sec));
	dpi_hkdf_expand_label(cli_sec, is_v2 ? "quicv2 key" : "quic key", key, 16);
	dpi_hkdf_expand_label(cli_sec, is_v2 ? "quicv2 iv" : "quic iv", iv, 12);
	dpi_hkdf_expand_label(cli_sec, is_v2 ? "quicv2 hp" : "quic hp", hp, 16);

	/* Header Protection removal: AES-128-ECB(hp, sample @ pn_off + 4) */
	if (aes_expandkey(&aes_ctx, hp, 16) != 0)
		return 0;
	aes_encrypt(&aes_ctx, mask, pkt + pn_off + 4);

	first_byte = pkt[0] ^ (mask[0] & 0x0fU);
	pn_len = (first_byte & 0x03U) + 1U;
	if (pn_off + pn_len + 16 > len || qlen <= pn_len + 16)
		return 0;

	for (i = 0; i < pn_len; i++)
		pn = (pn << 8) | (pkt[pn_off + i] ^ mask[1 + i]);

	pay_off = pn_off + pn_len;
	ct_len = min_t(size_t, len - pay_off, (size_t)(qlen - pn_len));
	if (ct_len <= 16)
		return 0;
	dec_len = min_t(size_t, ct_len - 16, work_cap);

	/* AES-128-GCM payload decryption via AES-128-CTR starting at counter = 2 */
	if (aes_expandkey(&aes_ctx, key, 16) != 0)
		return 0;
	memcpy(ctr, iv, 12);
	ctr[8]  ^= (u8)((pn >> 24) & 0xffU);
	ctr[9]  ^= (u8)((pn >> 16) & 0xffU);
	ctr[10] ^= (u8)((pn >> 8) & 0xffU);
	ctr[11] ^= (u8)(pn & 0xffU);

	for (i = 0; i < dec_len; i += 16) {
		u32 blk_ctr = 2U + (u32)(i >> 4);
		size_t chunk = min_t(size_t, 16, dec_len - i);
		size_t j;

		put_unaligned_be32(blk_ctr, ctr + 12);
		aes_encrypt(&aes_ctx, ks, ctr);
		for (j = 0; j < chunk; j++)
			work[i + j] = pkt[pay_off + i + j] ^ ks[j];
	}

	/* Scan decrypted QUIC frames for CRYPTO (0x06) at offset 0 -> TLS ClientHello */
	pos = 0;
	while (pos < dec_len) {
		u8 ftype = work[pos++];

		if (ftype == 0x00 || ftype == 0x01) { /* PADDING / PING */
			continue;
		} else if (ftype == 0x06) { /* CRYPTO frame */
			u64 coff = 0, clen = 0;
			size_t avail;

			if (!dpi_quic_varint(work, dec_len, &pos, &coff) ||
			    !dpi_quic_varint(work, dec_len, &pos, &clen))
				break;
			avail = min_t(size_t, dec_len - pos, (size_t)clen);
			if (coff == 0 && avail >= 39) {
				size_t sni_len = dpi_extract_clienthello_sni(work + pos, avail,
									     out, out_cap);
				if (sni_len > 0)
					return sni_len;
			}
			pos += avail;
		} else {
			break;
		}
	}
	return 0;
}

/* Extract standard UDP/53 DNS query QNAME. */
size_t dpi_extract_dns_qname(const u8 *data, size_t len, char *out, size_t out_cap)
{
	u16 flags, qdcount;
	size_t pos = 12, w = 0;
	char raw[DPI_HOST_LEN];

	if (!data || len < 17 || out_cap < 8)
		return 0;
	flags = get_unaligned_be16(data + 2);
	qdcount = get_unaligned_be16(data + 4);
	/* QR=0 (query), OPCODE=0 (standard), at least 1 question */
	if ((flags & 0xf800U) != 0 || qdcount == 0)
		return 0;

	while (pos < len) {
		u8 lab = data[pos++];

		if (lab == 0)
			break;
		if ((lab & 0xc0U) != 0 || pos + lab > len)
			return 0;
		if (w > 0) {
			if (w + 1 >= sizeof(raw))
				return 0;
			raw[w++] = '.';
		}
		if (w + lab >= sizeof(raw))
			return 0;
		memcpy(raw + w, data + pos, lab);
		w += lab;
		pos += lab;
	}
	if (w < 3 || pos + 4 > len)
		return 0;
	return dpi_copy_clean_host(out, out_cap, (const u8 *)raw, w);
}

static bool dpi_is_http_method(const u8 *d, size_t len)
{
	if (len < 16)
		return false;
	return (memcmp(d, "GET ", 4) == 0 ||
		memcmp(d, "POST ", 5) == 0 ||
		memcmp(d, "HEAD ", 5) == 0 ||
		memcmp(d, "PUT ", 4) == 0 ||
		memcmp(d, "DELETE ", 7) == 0 ||
		memcmp(d, "OPTIONS ", 8) == 0 ||
		memcmp(d, "CONNECT ", 8) == 0);
}

static size_t dpi_extract_http_host(const u8 *data, size_t len,
				    char *out, size_t out_cap)
{
	size_t pos = 0;

	if (!dpi_is_http_method(data, len))
		return 0;

	while (pos + 7 < len) {
		const u8 *nl = memchr(data + pos, '\n', len - pos);
		size_t line_start, line_end;

		if (!nl)
			break;
		line_start = (size_t)(nl - data) + 1;
		if (line_start + 6 >= len)
			break;
		if (data[line_start] == '\r' || data[line_start] == '\n')
			break;

		if (strncasecmp((const char *)(data + line_start), "host:", 5) == 0) {
			size_t v = line_start + 5;

			while (v < len && (data[v] == ' ' || data[v] == '\t'))
				v++;
			line_end = v;
			while (line_end < len && data[line_end] != '\r' &&
			       data[line_end] != '\n')
				line_end++;
			return dpi_copy_clean_host(out, out_cap,
						   data + v, line_end - v);
		}
		pos = line_start;
	}
	return 0;
}

/* Strict BitTorrent / DHT / uTP / Tracker detector to avoid gaming false positives. */
static bool dpi_detect_bt(u8 proto, u16 sport, u16 dport,
			  const u8 *d, size_t len)
{
	if (proto == IPPROTO_TCP) {
		if (len >= 20 && d[0] == 19 &&
		    memcmp(d + 1, "BitTorrent protocol", 19) == 0)
			return true;
		if (len >= 28 && memcmp(d, "GET ", 4) == 0 &&
		    (strnstr((const char *)d, "info_hash=", len) != NULL &&
		     strnstr((const char *)d, "peer_id=", len) != NULL))
			return true;
		return false;
	}

	if (proto == IPPROTO_UDP) {
		if (dport == 53 || sport == 53 || dport == 123 || sport == 123 ||
		    dport == 443 || sport == 443)
			return false;

		if (len >= 18 && d[0] == 'd' && d[1] == '1' && d[2] == ':' &&
		    (d[3] == 'a' || d[3] == 'r' || d[3] == 'q' || d[3] == 'e') &&
		    (strnstr((const char *)d, "2:id20:", len) != NULL ||
		     strnstr((const char *)d, "9:info_hash", len) != NULL ||
		     strnstr((const char *)d, "4:ping", len) != NULL ||
		     strnstr((const char *)d, "9:find_node", len) != NULL ||
		     strnstr((const char *)d, "9:get_peers", len) != NULL ||
		     strnstr((const char *)d, "13:announce_peer", len) != NULL))
			return true;

		if (len == 16 &&
		    get_unaligned_be64(d) == 0x0000041727101980ULL &&
		    get_unaligned_be32(d + 8) == 0)
			return true;

		if (len >= 20 && len <= 40 && sport > 1024 && dport > 1024 &&
		    d[0] == 0x41 && d[1] <= 2 &&
		    get_unaligned_be16(d + 18) == 0 &&
		    get_unaligned_be16(d + 16) <= 2) {
			u32 wnd = get_unaligned_be32(d + 12);

			if (wnd >= 16384 && wnd <= 4194304)
				return true;
		}
	}
	return false;
}

static bool dpi_port_is_p2p_excluded(u16 p)
{
	if (p <= 1024)
		return true;
	switch (p) {
	case 1701:	/* L2TP */
	case 3478:	/* STUN / TURN VoIP */
	case 3479:	/* STUN / TURN VoIP */
	case 4500:	/* IPsec NAT-T */
	case 5349:	/* STUNS / TURNS */
	case 8443:	/* Alt HTTPS / QUIC */
	case 51820:	/* WireGuard default */
		return true;
	default:
		break;
	}
	if ((p >= 16384 && p <= 16387) || (p >= 19302 && p <= 19309))
		return true;
	return false;
}

bool dpi_is_p2p_excluded_port(u16 sport, u16 dport)
{
	return dpi_port_is_p2p_excluded(sport) || dpi_port_is_p2p_excluded(dport);
}

static bool dpi_port_is_critical_udp(u16 p)
{
	switch (p) {
	case 53:	/* DNS */
	case 67:	/* DHCPv4 server */
	case 68:	/* DHCPv4 client */
	case 123:	/* NTP */
	case 500:	/* IKE / IPsec */
	case 546:	/* DHCPv6 client */
	case 547:	/* DHCPv6 server */
	case 853:	/* DNS over QUIC */
	case 3478:	/* STUN / TURN VoIP */
	case 3479:	/* STUN / TURN VoIP */
	case 4500:	/* IPsec NAT-T */
	case 5349:	/* STUNS / TURNS */
		return true;
	default:
		break;
	}
	if ((p >= 16384 && p <= 16387) || (p >= 19302 && p <= 19309))
		return true;
	return false;
}

/* Critical infrastructure & VoIP ports always exempt from wildcard protocol caps/blocks. */
bool dpi_is_critical_proto_port(u8 proto, u16 sport, u16 dport)
{
	if (proto == IPPROTO_UDP)
		return dpi_port_is_critical_udp(sport) || dpi_port_is_critical_udp(dport);
	if (proto == IPPROTO_TCP)
		return sport == 22 || dport == 22 || sport == 53 || dport == 53 ||
		       sport == 853 || dport == 853;
	return false;
}

/*
 * Stateless RFC 5389 / RFC 6347 / RFC 7983 / RFC 9147 WebRTC UDP classifier:
 *  - Detects STUN (exact 0x2112A442 magic cookie & length check),
 *  - Detects DTLS 1.0/1.2 Handshake (0x16) and Application Data (0x17),
 *  - Flags DTLS 1.3 unified header candidates (0x20..0x3f),
 *  - Flags SRTP/SRTCP media packets (0x80..0xbf) so voice/video calls are never
 *    mistaken for WebRTC DataChannel P2P/PCDN uploads.
 */
void dpi_probe_webrtc_udp(u16 sport, u16 dport,
			  const u8 *d, size_t len,
			  struct dpi_udp_probe *out)
{
	size_t off = 0;
	u8 recs = 0, app_bulk = 0;
	u32 app_bytes = 0;
	bool saw_hs = false, saw_app = false;

	memset(out, 0, sizeof(*out));
	if (!d || len < 12 || dpi_is_p2p_excluded_port(sport, dport))
		return;

	/* RFC 5389 STUN: top 2 bits 00, magic cookie 0x2112A442, exact 4B-aligned length */
	if (len >= 20 && (d[0] & 0xc0U) == 0x00U &&
	    get_unaligned_be32(d + 4) == 0x2112a442U) {
		u16 mlen = get_unaligned_be16(d + 2);

		if ((mlen & 3U) == 0 && (size_t)mlen + 20U == len) {
			out->is_stun = true;
			return;
		}
	}

	/* RFC 7983 SRTP / SRTCP candidate (first byte 128..191, RTP version 2) */
	if ((d[0] & 0xc0U) == 0x80U) {
		out->is_srtp_cand = true;
		return;
	}

	/* RFC 6347 DTLS 1.0 (0xfeff) / 1.2 (0xfefd) single or coalesced records */
	if (len >= 13 && d[0] >= 0x14U && d[0] <= 0x17U &&
	    d[1] == 0xfeU && (d[2] == 0xfdU || d[2] == 0xffU)) {
		while (off + 13U <= len && recs < 8U) {
			u8 ctype = d[off];
			u16 rlen;

			if (ctype < 0x14U || ctype > 0x17U ||
			    d[off + 1] != 0xfeU ||
			    (d[off + 2] != 0xfdU && d[off + 2] != 0xffU))
				break;
			rlen = get_unaligned_be16(d + off + 11);
			if (off + 13U + rlen > len)
				break;
			if (ctype == 0x16U) {
				saw_hs = true;
			} else if (ctype == 0x17U) {
				saw_app = true;
				app_bytes += rlen;
				if (rlen >= 400U && app_bulk < 255U)
					app_bulk++;
			}
			off += 13U + rlen;
			recs++;
		}
		if (recs > 0 && off == len) {
			out->is_dtls_hs = saw_hs;
			if (saw_app) {
				out->is_dtls_app = true;
				out->dtls_app_bulk = app_bulk;
				out->dtls_app_bytes = (u16)min_t(u32, app_bytes, 65535U);
			}
			return;
		}
	}

	/* RFC 9147 DTLS 1.3 unified ciphertext candidate (only consumed after STUN+DTLS_HS) */
	if (len >= 24 && (d[0] & 0xe0U) == 0x20U)
		out->is_dtls13_cand = true;
}

static const void *dpi_memmem(const u8 *hay, size_t hlen,
			      const u8 *needle, size_t nlen)
{
	size_t i;

	if (nlen == 0 || nlen > hlen)
		return NULL;
	for (i = 0; i <= hlen - nlen; i++) {
		if (hay[i] == needle[0] && memcmp(hay + i, needle, nlen) == 0)
			return hay + i;
	}
	return NULL;
}

void dpi_inspect_port_bsig(const struct dpi_ruleset *rs,
			   u8 proto, u16 sport, u16 dport,
			   struct dpi_match_result *res)
{
	u32 i;

	if (!rs || !rs->n_sigs || (!rs->n_blocked_sigs && !rs->block_grp_mask))
		return;

	for (i = 0; i < rs->n_sigs; i++) {
		const struct dpi_sig_rule *sr = &rs->sigs[i];
		bool sr_blk;

		if (sr->n_bytes || sr->lit_len || sr->min_len || sr->max_len)
			continue;
		if (!sr->port_min && !sr->port_max)
			continue;
		if (sr->proto && sr->proto != proto)
			continue;
		if (!((dport >= sr->port_min && dport <= sr->port_max) ||
		      (sport >= sr->port_min && sport <= sr->port_max)))
			continue;
		sr_blk = (sr->blocked != 0) ||
			(sr->audit_grp > 0 && sr->audit_grp <= DPI_AUDIT_GRP_MAX &&
			 (rs->block_grp_mask & BIT(sr->audit_grp)));
		if (sr_blk) {
			res->matched = true;
			res->blocked = true;
			res->cos = DPI_COS_BLOCK;
			res->source = DPI_SRC_PORT_SIG;
			res->audit_grp = sr->audit_grp;
			res->app_slot = sr->app_slot;
			return;
		}
	}
}

void dpi_inspect_payload(const struct dpi_ruleset *rs,
			 u8 proto, u16 sport, u16 dport,
			 const u8 *payload, size_t len,
			 u8 *quic_work_buf, size_t quic_work_cap,
			 bool anti_bt, u8 bt_cos, bool allow_quic,
			 struct dpi_match_result *res)
{
	size_t hlen = 0;
	bool has_any_blocks;
	u32 i;

	memset(res, 0, sizeof(*res));
	has_any_blocks = dpi_ruleset_has_blocks(rs);

	if (payload && len > 0) {
		/*
		 * 1. BitTorrent / DHT / uTP / Tracker detection.
		 * Do NOT return early when non-BT block rules exist, otherwise a
		 * spoofed BT header or ?info_hash=&peer_id= query bypasses bdom/bsig.
		 */
		if (anti_bt && dpi_detect_bt(proto, sport, dport, payload, len)) {
			bool bt_blk = rs && !!(rs->block_grp_mask & BIT(DPI_AUDIT_GRP_BT));

			res->matched = true;
			res->is_bt = true;
			res->blocked = bt_blk;
			res->cos = bt_blk ? DPI_COS_BLOCK : (bt_cos & 0x7);
			res->source = DPI_SRC_BT_DPI;
			res->audit_grp = DPI_AUDIT_GRP_BT;
			if (bt_blk || !has_any_blocks)
				return;
		}

		/* 2. TLS ClientHello SNI & HTTP Host (TCP) or QUIC v1/v2 Initial SNI (UDP/443) */
		if (proto == IPPROTO_TCP) {
			hlen = dpi_extract_tls_sni(payload, len, res->host, sizeof(res->host));
			if (hlen > 0) {
				const struct dpi_dom_rule *dr = dpi_lookup_domain_suffix(rs, res->host, hlen);

				res->host_source = DPI_SRC_TLS_SNI;
				if (dr) {
					bool dr_blk = dpi_dom_rule_is_blocked(rs, dr);

					if (dr_blk || !res->matched) {
						res->matched = true;
						res->blocked = dr_blk;
						if (dr_blk)
							res->is_bt = false;
						res->cos = dr_blk ? DPI_COS_BLOCK :
							   ((dr->cos <= 7) ? dr->cos : DPI_COS_AUDIT);
						res->source = DPI_SRC_TLS_SNI;
						res->audit_grp = dr->audit_grp;
						res->app_slot = dr->app_slot;
					}
					if (dr_blk || !rs ||
					    (!rs->n_blocked_sigs && !rs->block_grp_mask &&
					     !(rs->n_limit_port_sigs && dr->audit_grp <= 10)))
						return;
				}
			} else {
				hlen = dpi_extract_http_host(payload, len, res->host, sizeof(res->host));
				if (hlen > 0) {
					const struct dpi_dom_rule *dr = dpi_lookup_domain_suffix(rs, res->host, hlen);

					res->host_source = DPI_SRC_HTTP_HOST;
					if (dr) {
						bool dr_blk = dpi_dom_rule_is_blocked(rs, dr);

						if (dr_blk || !res->matched) {
							res->matched = true;
							res->blocked = dr_blk;
							if (dr_blk)
								res->is_bt = false;
							res->cos = dr_blk ? DPI_COS_BLOCK :
								   ((dr->cos <= 7) ? dr->cos : DPI_COS_AUDIT);
							res->source = DPI_SRC_HTTP_HOST;
							res->audit_grp = dr->audit_grp;
							res->app_slot = dr->app_slot;
						}
						if (dr_blk || !rs || (!rs->n_blocked_sigs && !rs->block_grp_mask))
							return;
					}
				}
			}
		} else if (proto == IPPROTO_UDP && allow_quic &&
			   (dport == 443 || dport == 8443) && len >= 64 &&
			   (payload[0] & 0xc0U) == 0xc0U) {
			hlen = dpi_extract_quic_sni(payload, len, quic_work_buf, quic_work_cap,
						    res->host, sizeof(res->host));
			if (hlen > 0) {
				const struct dpi_dom_rule *dr = dpi_lookup_domain_suffix(rs, res->host, hlen);

				res->host_source = DPI_SRC_QUIC_SNI;
				if (dr) {
					bool dr_blk = dpi_dom_rule_is_blocked(rs, dr);

					if (dr_blk || !res->matched) {
						res->matched = true;
						res->blocked = dr_blk;
						if (dr_blk)
							res->is_bt = false;
						res->cos = dr_blk ? DPI_COS_BLOCK :
							   ((dr->cos <= 7) ? dr->cos : DPI_COS_AUDIT);
						res->source = DPI_SRC_QUIC_SNI;
						res->audit_grp = dr->audit_grp;
						res->app_slot = dr->app_slot;
					}
					if (dr_blk || !rs ||
					    (!rs->n_blocked_sigs && !rs->block_grp_mask &&
					     !(rs->n_limit_port_sigs && dr->audit_grp <= 10)))
						return;
				}
			}
		}
	}

	/* 3. Native OpenAppFilter byte-offset + literal + port rules (block rules always take priority) */
	if (!rs || !rs->n_sigs)
		return;

	for (i = 0; i < rs->n_sigs; i++) {
		const struct dpi_sig_rule *sr = &rs->sigs[i];
		bool sr_blk;
		bool needs_payload = (sr->n_bytes > 0 || sr->lit_len > 0 || sr->min_len > 0);
		u8 j;

		if (needs_payload && (!payload || len == 0))
			continue;
		if (sr->proto && sr->proto != proto)
			continue;
		if (sr->port_min || sr->port_max) {
			bool dp_ok = (dport >= sr->port_min && dport <= sr->port_max);
			bool sp_ok = (sport >= sr->port_min && sport <= sr->port_max);

			if (!dp_ok && !sp_ok)
				continue;
		}
		if (sr->min_len && len < sr->min_len)
			continue;
		if (sr->max_len && len > sr->max_len)
			continue;
		for (j = 0; j < sr->n_bytes; j++) {
			if (sr->bytes[j].offset >= len ||
			    payload[sr->bytes[j].offset] != sr->bytes[j].value)
				break;
		}
		if (j < sr->n_bytes)
			continue;
		if (sr->lit_len && !dpi_memmem(payload, len, sr->literal, sr->lit_len))
			continue;

		sr_blk = (sr->blocked != 0) ||
			(sr->audit_grp > 0 && sr->audit_grp <= DPI_AUDIT_GRP_MAX &&
			 (rs->block_grp_mask & BIT(sr->audit_grp)));
		if (sr_blk) {
			res->matched = true;
			res->blocked = true;
			res->is_bt = false;
			res->cos = DPI_COS_BLOCK;
			res->source = (sr->n_bytes || sr->lit_len) ? DPI_SRC_OAF_BYTES : DPI_SRC_PORT_SIG;
			res->audit_grp = sr->audit_grp;
			res->app_slot = sr->app_slot;
			return;
		}
		/*
		 * Defer non-blocked port-only classification until an L4 payload packet arrives
		 * (len > 0) so TCP SYN packets never prematurely finalize DPI_MARK_DONE before
		 * TLS SNI / HTTP Host / OAF byte block rules can inspect the first payload.
		 */
		if (!res->matched && len > 0) {
			res->matched = true;
			res->blocked = false;
			res->cos = (sr->cos <= 7) ? sr->cos : DPI_COS_AUDIT;
			res->source = (sr->n_bytes || sr->lit_len) ? DPI_SRC_OAF_BYTES : DPI_SRC_PORT_SIG;
			res->audit_grp = sr->audit_grp;
			res->app_slot = sr->app_slot;
		} else if (res->matched && !res->blocked && !res->is_bt &&
			   res->audit_grp <= 10 && sr->is_limit &&
			   (sr->port_min || sr->port_max) && sr->audit_grp >= 11 &&
			   sr->audit_grp <= DPI_AUDIT_GRP_MAX) {
			/*
			 * Explicit custom port-range app_limit overrides passive category
			 * audit group (1..10) while preserving extracted SNI host and CoS.
			 */
			res->audit_grp = sr->audit_grp;
			res->app_slot = sr->app_slot;
		}
	}
}
