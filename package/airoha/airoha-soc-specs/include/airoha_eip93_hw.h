/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * EIP-93 packet engine register offsets and descriptor facts.
 * Re-derived from the read-only vendor header
 * linux/drivers/crypto/airoha-eip93/eip93-regs.h:
 *   register offsets             lines 15-76, 44-49, 60-65
 *   PE_CONFIG bits               lines 202-216 (resetPE bit0, resetRing bit1,
 *                                peMode bits8:9 = 3, enCDRupdate bit10)
 *   CLOCK_CTRL bits              lines 237-248 (PE bit0, AES bit2, HASH bit4)
 *   BUF_THRESH bits              lines 249-258 (input [7:0], output [23:16])
 *   RING_THRESH bits             lines 259-270 (CDRThresh [9:0],
 *                                RDTimeout [29:26], enTimeout bit31)
 *   RING_CONFIG bits             lines 271-280 (ringSize [9:0],
 *                                ringOffset [23:16], 4-byte units)
 *   SA_CMD_0 / SA_CMD_1          lines 281-325
 *   saRecord_s (128 bytes)       lines 326-343
 *   PE_CTRL_STAT / PE_LENGTH     lines 344-370
 *   eip93_descriptor_s (32 B)    lines 371-381
 * 
 */
#ifndef AIROHA_EIP93_HW_H
#define AIROHA_EIP93_HW_H

#ifdef __KERNEL__
#include <linux/types.h>
#else
#include <stdint.h>
typedef uint32_t u32;
#ifndef __packed
#define __packed __attribute__((packed))
#endif
#endif
#ifndef __KERNEL__
#ifndef BIT
#define BIT(x) (1U << (x))
#endif
#endif

#define EIP93_PE_CTRL_STAT		0x00U
#define EIP93_PE_SOURCE_ADDR		0x04U
#define EIP93_PE_DEST_ADDR		0x08U
#define EIP93_PE_SA_ADDR		0x0cU
#define EIP93_PE_ADDR			0x10U
#define EIP93_PE_USER_ID		0x18U
#define EIP93_PE_LENGTH			0x1cU

#define EIP93_PE_CDR_BASE		0x80U
#define EIP93_PE_RDR_BASE		0x84U
#define EIP93_PE_RING_CONFIG		0x88U
#define EIP93_PE_RING_THRESH		0x8cU
#define EIP93_PE_CD_COUNT		0x90U
#define EIP93_PE_RD_COUNT		0x94U
#define EIP93_PE_RING_RW_PNTR		0x98U

#define EIP93_PE_CONFIG			0x100U
#define EIP93_PE_STATUS			0x104U
#define EIP93_PE_BUF_THRESH		0x10cU
#define EIP93_PE_ENDIAN_CONFIG		0x1ccU
#define EIP93_PE_CLOCK_CTRL		0x1e8U
#define EIP93_PE_OPTION_1		0x1f4U
#define EIP93_PE_OPTION_0		0x1f8U
#define EIP93_PE_REVISION		0x1fcU

#define EIP93_INT_UNMASK_STAT		0x200U
#define EIP93_INT_MASK_STAT		0x204U
#define EIP93_INT_CLR			0x204U
#define EIP93_INT_MASK			0x208U
#define EIP93_INT_CFG			0x20cU
#define EIP93_MASK_ENABLE		0x210U
#define EIP93_MASK_DISABLE		0x214U

#define EIP93_PE_CONFIG_RESET_PE	BIT(0)
#define EIP93_PE_CONFIG_RESET_RING	BIT(1)
#define EIP93_PE_CONFIG_MODE_SHIFT	8
#define EIP93_PE_CONFIG_MODE_MASK	(0x3U << 8)
#define EIP93_PE_CONFIG_CDR_UPDATE	BIT(10)

#define EIP93_CLK_PE			BIT(0)
#define EIP93_CLK_DES			BIT(1)
#define EIP93_CLK_AES			BIT(2)
#define EIP93_CLK_HASH			BIT(4)

#define EIP93_BUF_INPUT_SHIFT		0
#define EIP93_BUF_OUTPUT_SHIFT		16
#define EIP93_RING_CFG_SIZE_MASK	0x3ffU
#define EIP93_RING_CFG_OFFSET_SHIFT	16
#define EIP93_RING_CFG_OFFSET_MASK	(0xffU << 16)
#define EIP93_RING_THR_CDR_MASK		0x3ffU
#define EIP93_RING_THR_RD_TIMEOUT_SHIFT	26
#define EIP93_RING_THR_EN_TIMEOUT	BIT(31)
#define EIP93_RD_COUNT_MASK		0x7ffU

/* SA_CMD_0 */
#define EIP93_SA0_DIRECTION		BIT(3)
#define EIP93_SA0_PADTYPE_SHIFT		6
#define EIP93_SA0_CIPHER_SHIFT		8
#define EIP93_SA0_HASH_SHIFT		12
#define EIP93_SA0_IVSOURCE_SHIFT	24
#define EIP93_SA0_SAVEIV		BIT(28)

/* SA_CMD_1 */
#define EIP93_SA1_CIPHER_MODE_SHIFT	8
#define EIP93_SA1_AES_KEYLEN_SHIFT	24

#define EIP93_CIPHER_AES		3U
#define EIP93_CIPHER_NONE		15U
#define EIP93_HASH_NONE			15U
#define EIP93_PAD_TYPE_3		3U
#define EIP93_MODE_ECB			0U
#define EIP93_MODE_CBC			1U
#define EIP93_MODE_CTR			2U

/* PE descriptor status word */
#define EIP93_DESC_HOST_READY		BIT(0)
#define EIP93_DESC_PE_READY		BIT(1)
#define EIP93_DESC_ERR_SHIFT		16
#define EIP93_DESC_ERR_MASK		0xffU
#define EIP93_DESC_LEN_MASK		0xfffffU
#define EIP93_DESC_LEN_HOST_READY	BIT(22)

struct eip93_sa {
	u32 sa_cmd0;
	u32 sa_cmd1;
	u32 key[8];
	u32 i_digest[8];
	u32 o_digest[8];
	u32 spi;
	u32 seq_num[2];
	u32 seq_num_mask[2];
	u32 nonce;
} __packed;

struct eip93_sa_state {
	u32 iv[4];
	u32 byte_cnt[2];
	u32 i_digest[8];
} __packed;

struct eip93_desc {
	u32 ctrl_stat;
	u32 src_addr;
	u32 dst_addr;
	u32 sa_addr;
	u32 state_addr;
	u32 arc4_addr;
	u32 user_id;
	u32 length;
} __packed;

_Static_assert(sizeof(struct eip93_sa) == 128, "EIP93 SA record must be 128B");
_Static_assert(sizeof(struct eip93_desc) == 32, "EIP93 descriptor must be 32B");

#endif /* AIROHA_EIP93_HW_H */
