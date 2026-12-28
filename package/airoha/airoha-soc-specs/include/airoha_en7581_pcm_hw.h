/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Airoha EN7581 / AN7581 SCU, CHIP_SCU, ISI-SPI, and PCM1 Gen2 DMA
 * Hardware Register Map & Descriptor ABI.
 *
 * Clean-room hardware register definitions.
 */

#ifndef _AIROHA_EN7581_PCM_HW_H_
#define _AIROHA_EN7581_PCM_HW_H_

#ifdef __KERNEL__
#include <linux/bits.h>
#include <linux/build_bug.h>
#include <linux/stddef.h>
#include <linux/types.h>
#else
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <linux/types.h>

#ifndef BIT
#define BIT(nr)			(1UL << (nr))
#endif
#ifndef GENMASK
#define GENMASK(h, l) \
	(((~0UL) - (1UL << (l)) + 1) & (~0UL >> (sizeof(unsigned long) * 8 - 1 - (h))))
#endif
#ifndef static_assert
#define static_assert		_Static_assert
#endif
#endif

/* =========================================================================
 * System Control Units (SCU @ 0x1fb00000, CHIP_SCU @ 0x1fa20000)
 * ========================================================================= */

#define EN7581_SCU_VOIP_BUS_MODE		0x0094u
#define EN7581_SCU_VOIP_BUS_MODE_MASK		0x0000000fu
#define EN7581_SCU_VOIP_BUS_MODE_ZSI		0x00000005u /* BIT(0) | BIT(2) = ZSI/CSI */
#define EN7581_SCU_VOIP_BUS_MODE_ISI		0x0000000fu /* BITS[3:0] = 0xf for ISI */

#define EN7581_SCU_RST_CTRL1			0x0834u
#define EN7581_SCU_RST_PCM1_ISI			BIT(0)
#define EN7581_SCU_RST_ISI_SPI			BIT(4)
#define EN7581_SCU_RST_PCM1_SOFT		BIT(11)
#define EN7581_SCU_RST_PCM2_ISI			BIT(17)

#define EN7581_CHIP_SCU_VOIP_PINMUX		0x01d0u
#define EN7581_CHIP_SCU_VOIP_PINMUX_MASK	0x00000c01u
#define EN7581_CHIP_SCU_VOIP_PINMUX_VAL		0x00000c01u /* BIT(0) | BIT(10) | BIT(11) */

#define EN7581_CHIP_SCU_VOIP_CLKSRC		0x0218u
#define EN7581_CHIP_SCU_VOIP_CLKSRC_MASK	0x003f3300u
#define EN7581_CHIP_SCU_VOIP_CLKSRC_VAL		0x00031000u /* preserves pcm_spi/cs1 + BIT(12) */

/* =========================================================================
 * ISI-SPI Serial Wrapper Controller (0x1fbd1000, size 0x1000)
 * ========================================================================= */

#define EN7581_ISI_TX_DATA			0x0004u
#define EN7581_ISI_CTRL_STAT			0x0008u
#define EN7581_ISI_RX_KICK			BIT(0)
#define EN7581_ISI_TX_DONE			BIT(1)
#define EN7581_ISI_RX_DONE			BIT(2)

#define EN7581_ISI_RX_DATA			0x000cu

#define EN7581_ISI_WRAPPER_CFG			0x0010u
#define EN7581_ISI_WRAPPER_CFG_ENABLE		0x00000019u /* BIT(0) | BIT(3) | BIT(4) */

#define EN7581_ISI_CHAN_SEL			0x0014u

#define EN7581_ISI_POLL_STEP_US			2u
#define EN7581_ISI_POLL_TIMEOUT_US		2000u

/* =========================================================================
 * PCM1 / TDM Gen2 DMA Engine (0x1fbd0000, size 0x1000, IRQ GIC_SPI 27)
 * ========================================================================= */

#define EN7581_PCM_IFACE_CTRL			0x0000u
#define EN7581_PCM_IFACE_CTRL_WRITABLE_MASK	0x1f7f1f1fu
#define EN7581_PCM_IFACE_CTRL_DEFAULT		0xf5051306u
#define EN7581_PCM_IFACE_CFG_VALID		BIT(26)
#define EN7581_PCM_IFACE_LOOPBACK		BIT(25)
#define EN7581_PCM_IFACE_BIT17_SILENCE_BUG	BIT(17) /* Must remain 0 on EN7581 */
#define EN7581_PCM_IFACE_BIT_DELAY_1		BIT(12)

/* Timeslot registers: 2 channels per 32-bit word */
#define EN7581_PCM_TX_SLOT0			0x0004u
#define EN7581_PCM_TX_SLOT1			0x0008u
#define EN7581_PCM_TX_SLOT2			0x000cu
#define EN7581_PCM_TX_SLOT3			0x0010u
#define EN7581_PCM_RX_SLOT0			0x0014u
#define EN7581_PCM_RX_SLOT1			0x0018u
#define EN7581_PCM_RX_SLOT2			0x001cu
#define EN7581_PCM_RX_SLOT3			0x0020u

/* Extended timeslot registers (channels 8..31) */
#define EN7581_PCM_TX_SLOT_EXT(idx)		(0x0048u + (((idx) - 4u) * 4u))
#define EN7581_PCM_RX_SLOT_EXT(idx)		(0x0078u + (((idx) - 4u) * 4u))

#define EN7581_PCM_SLOT_BIT_MASK		0x03ffu
#define EN7581_PCM_SLOT_16BIT_LINEAR		BIT(12)

#define EN7581_PCM_ISR				0x0024u
#define EN7581_PCM_IMR				0x0028u
#define EN7581_PCM_IRQ_VALID_MASK		0x000007ffu
#define EN7581_PCM_IRQ_TX_DONE			BIT(2)
#define EN7581_PCM_IRQ_RX_DONE			BIT(3)
#define EN7581_PCM_IRQ_TX_EOR			BIT(4)
#define EN7581_PCM_IRQ_RX_EOR			BIT(5)
#define EN7581_PCM_IRQ_TX_UNDERRUN		BIT(6)
#define EN7581_PCM_IRQ_RX_OVERRUN		BIT(7)
#define EN7581_PCM_IRQ_AHB_ERR			BIT(8)
#define EN7581_PCM_IRQ_ERR_MASK			0x000007c0u /* GENMASK(10, 6) */
#define EN7581_PCM_IRQ_ENABLE_ALL		0x000007fcu /* GENMASK(10, 2) */

#define EN7581_PCM_TX_POLL			0x002cu
#define EN7581_PCM_RX_POLL			0x0030u
#define EN7581_PCM_TX_DESC_BASE			0x0034u
#define EN7581_PCM_RX_DESC_BASE			0x0038u

#define EN7581_PCM_RING_CFG			0x003cu
#define EN7581_PCM_DESC_WORDS			3u	/* 12-byte Gen2 descriptor */
#define EN7581_PCM_RING_COUNT			15u	/* 15 descriptors per ring */
#define EN7581_PCM_RING_CFG_GEN2 \
	((EN7581_PCM_DESC_WORDS << 4) | EN7581_PCM_RING_COUNT) /* 0x3f */

#define EN7581_PCM_DMA_CTRL			0x0040u
#define EN7581_PCM_DMA_TX_EN			BIT(0)
#define EN7581_PCM_DMA_RX_EN			BIT(1)
#define EN7581_PCM_DMA_CH_MASK_SHIFT		24u
#define EN7581_PCM_DMA_CH0_MASK			(1u << EN7581_PCM_DMA_CH_MASK_SHIFT)

#define EN7581_PCM_CHAN_ENABLE			0x00acu
#define EN7581_PCM_CHAN0_EN			BIT(0)

/* =========================================================================
 * PCM Frame Geometry & Gen2 12-Byte DMA Descriptor ABI
 * ========================================================================= */

#define EN7581_PCM_SAMPLE_RATE			8000u
#define EN7581_PCM_FRAME_SAMPLES		80u	/* 10 ms @ 8 kHz */
#define EN7581_PCM_SAMPLE_BYTES			2u	/* S16_LE */
#define EN7581_PCM_FRAME_BYTES \
	(EN7581_PCM_FRAME_SAMPLES * EN7581_PCM_SAMPLE_BYTES) /* 160 bytes */

#define EN7581_PCM_SLAB_SLOTS			8u
#define EN7581_PCM_DESC_BUF_STRIDE \
	(EN7581_PCM_SLAB_SLOTS * EN7581_PCM_FRAME_BYTES) /* 1280 bytes, 64B aligned */

#define EN7581_PCM_DESC_OWN			((__u32)1u << 31)
#define EN7581_PCM_DESC_LEN_MASK		0x000003ffu

struct en7581_pcm_desc {
	__le32 status;		/* BIT(31)=OWN (1=DMA, 0=CPU), [9:0]=samples */
	__le32 ch_valid;	/* Active channel bitmask (0x00000001 = ch 0) */
	__le32 buf_addr;	/* Full 32-bit DMA physical address of buffer */
};

/* Compile-time Gen2 DMA ABI verification */
static_assert(sizeof(struct en7581_pcm_desc) == 12,
	      "EN7581 Gen2 PCM descriptor must be exactly 12 bytes");
static_assert(offsetof(struct en7581_pcm_desc, status) == 0,
	      "en7581_pcm_desc.status offset must be 0");
static_assert(offsetof(struct en7581_pcm_desc, ch_valid) == 4,
	      "en7581_pcm_desc.ch_valid offset must be 4");
static_assert(offsetof(struct en7581_pcm_desc, buf_addr) == 8,
	      "en7581_pcm_desc.buf_addr offset must be 8");
static_assert(EN7581_PCM_RING_CFG_GEN2 == 0x3fu,
	      "EN7581 PCM_RING_CFG must equal 0x3f");
static_assert((EN7581_PCM_DESC_BUF_STRIDE % 64u) == 0,
	      "EN7581 DMA frame buffer stride must be 64-byte aligned");
static_assert((EN7581_PCM_IFACE_CTRL_DEFAULT & EN7581_PCM_IFACE_BIT17_SILENCE_BUG) == 0,
	      "EN7581 PCM_IFACE_CTRL default must keep bit 17 clear");

/* =========================================================================
 * Pure Inline Helpers
 * ========================================================================= */

static inline __u32 en7581_pcm_pack_slot_pair(__u16 even_bit, bool even_16bit,
					      __u16 odd_bit, bool odd_16bit)
{
	__u32 lo = ((__u32)even_bit & EN7581_PCM_SLOT_BIT_MASK) |
		   (even_16bit ? (__u32)EN7581_PCM_SLOT_16BIT_LINEAR : 0u);
	__u32 hi = ((__u32)odd_bit & EN7581_PCM_SLOT_BIT_MASK) |
		   (odd_16bit ? (__u32)EN7581_PCM_SLOT_16BIT_LINEAR : 0u);

	return lo | (hi << 16);
}

static inline __u32 en7581_pcm_desc_status(__u16 samples, bool dma_owns)
{
	__u32 val = (__u32)samples & EN7581_PCM_DESC_LEN_MASK;

	if (dma_owns)
		val |= EN7581_PCM_DESC_OWN;
	return val;
}

static inline __u32 en7581_pcm_iface_sanitize(__u32 iface_ctrl)
{
	return iface_ctrl & ~(__u32)EN7581_PCM_IFACE_BIT17_SILENCE_BUG;
}

/*
 * EN7581 DRAM spans 0x80000000..0xbfffffff (1 GiB) or 0x80000000..0xffffffff
 * (2 GiB). All 32 DMA address bits MUST be preserved verbatim without upper-bit
 * masking so 2 GiB boards never corrupt bit 30.
 */
static inline bool en7581_pcm_dma_addr_valid(__u64 dma_addr)
{
	return (dma_addr & ~0xffffffffULL) == 0ULL;
}

static inline __u32 en7581_pcm_dma_addr_to_reg(__u64 dma_addr)
{
	return (__u32)dma_addr;
}

#endif /* _AIROHA_EN7581_PCM_HW_H_ */
