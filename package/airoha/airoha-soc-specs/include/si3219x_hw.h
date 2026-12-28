/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Si32192 / Si3219x SLIC Hardware Register Map, RAM Addresses,
 * SPI Framing Constants, and 29-bit RAM / Fixed-Point Gain Helpers.
 *
 * Clean-room hardware register definitions (zero-blob ROM DSP mode).
 */

#ifndef _SI3219X_HW_H_
#define _SI3219X_HW_H_

#ifdef __KERNEL__
#include <linux/bits.h>
#include <linux/math64.h>
#include <linux/types.h>
#else
#include <stdbool.h>
#include <stdint.h>
#include <linux/types.h>

#ifndef BIT
#define BIT(nr)		(1UL << (nr))
#endif
#endif

/* =========================================================================
 * SPI / ISI Wire Framing Constants
 * ========================================================================= */

#define SI3219X_SPI_CMD_WRITE		0x20u
#define SI3219X_SPI_CMD_READ		0x60u
#define SI3219X_SPI_CMD_BCAST_WRITE	0xa0u
#define SI3219X_SPI_CH_SHIFT		4u
#define SI3219X_REG_ADDR_MASK		0x7fu

/* =========================================================================
 * Direct Register Map (0x00 .. 0x7e)
 * ========================================================================= */

#define SI3219X_REG_ID			0x00u
#define SI3219X_REG_RESET		0x01u
#define SI3219X_REG_MSTRSTAT		0x03u
#define SI3219X_MSTRSTAT_LOCK_MASK	0x1fu

#define SI3219X_REG_RAMSTAT		0x04u
#define SI3219X_RAMSTAT_BUSY		BIT(0)

#define SI3219X_REG_RAM_ADDR_HI		0x05u
#define SI3219X_REG_RAM_DATA_B0		0x06u
#define SI3219X_REG_RAM_DATA_B1		0x07u
#define SI3219X_REG_RAM_DATA_B2		0x08u
#define SI3219X_REG_RAM_DATA_B3		0x09u
#define SI3219X_REG_RAM_ADDR_LO		0x0au

#define SI3219X_REG_PCMMODE		0x0bu
#define SI3219X_PCMMODE_FMT_16LIN	0x03u
#define SI3219X_PCMMODE_PCM_EN		BIT(4)
#define SI3219X_PCMMODE_TRI_STATE	BIT(5)
#define SI3219X_PCMMODE_INIT		0x23u
#define SI3219X_PCMMODE_ENABLED		0x33u

#define SI3219X_REG_PCMTXLO		0x0cu
#define SI3219X_REG_PCMTXHI		0x0du
#define SI3219X_PCMTXHI_TX_EDGE		BIT(4)
#define SI3219X_PCMTXHI_HI_MASK		0x03u

#define SI3219X_REG_PCMRXLO		0x0eu
#define SI3219X_REG_PCMRXHI		0x0fu
#define SI3219X_PCMRXHI_HI_MASK		0x03u

#define SI3219X_REG_IRQ0		0x11u
#define SI3219X_REG_IRQ1		0x12u
#define SI3219X_REG_IRQ2		0x13u
#define SI3219X_REG_IRQ3		0x14u
#define SI3219X_REG_IRQ4		0x15u

#define SI3219X_REG_IRQEN1		0x16u
#define SI3219X_REG_IRQEN2		0x17u
#define SI3219X_REG_IRQEN3		0x18u
#define SI3219X_REG_IRQEN4		0x19u
#define SI3219X_IRQEN1_INIT		0x50u
#define SI3219X_IRQEN2_HOOK_RTIP	0x03u /* Hook + ring-trip only (no HW DTMF) */
#define SI3219X_IRQEN3_INIT		0x03u
#define SI3219X_IRQEN4_INIT		0x00u

#define SI3219X_REG_CALR0		0x1au
#define SI3219X_REG_CALR1		0x1bu
#define SI3219X_REG_CALR2		0x1cu
#define SI3219X_REG_CALR3		0x1du
#define SI3219X_CALR3_START		BIT(7)

#define SI3219X_REG_LINEFEED		0x1eu
#define SI3219X_LINEFEED_STATE_MASK	0x0fu
#define SI3219X_LINEFEED_ACTUAL_MASK	0xf0u
#define SI3219X_LINEFEED_RING_EXIT_BUSY	0x40u

#define SI3219X_REG_LCRRTP		0x22u
#define SI3219X_LCRRTP_RTIP		BIT(0)
#define SI3219X_LCRRTP_LCR		BIT(1)

#define SI3219X_REG_RINGCON		0x26u
#define SI3219X_RINGCON_SW_CADENCE	0x80u
#define SI3219X_REG_RINGTALO		0x27u
#define SI3219X_REG_RINGTAHI		0x28u
#define SI3219X_REG_RINGTILO		0x29u
#define SI3219X_REG_RINGTIHI		0x2au

#define SI3219X_REG_LOOPBACK		0x2bu
#define SI3219X_LOOPBACK_PCM		BIT(0)

#define SI3219X_REG_DIGCON		0x2cu
#define SI3219X_DIGCON_WB_MASK		0x0cu
#define SI3219X_DIGCON_HPF_BYPASS	BIT(4)

#define SI3219X_REG_ZSYNTH_SCALE	0x2du
#define SI3219X_ZSYNTH_SCALE_600R	0x59u
#define SI3219X_ZSYNTH_SCALE_CN		0x8eu
#define SI3219X_ZSYNTH_SCALE_RAW	0x00u

#define SI3219X_REG_DIAG1		0x2eu
#define SI3219X_DIAG1_POST_CAL		0x04u

#define SI3219X_REG_ENHANCE		0x2fu
#define SI3219X_ENHANCE_CAL_MASK	0x07u
#define SI3219X_ENHANCE_NORMAL		0x10u

#define SI3219X_REG_USERSTAT		0x42u
#define SI3219X_REG_CLKCON		0x44u
#define SI3219X_REG_AUTO		0x50u
#define SI3219X_AUTO_INIT		0x2fu
#define SI3219X_AUTO_NORMAL		0x3fu
#define SI3219X_AUTO_RING_TRIP_BIT	BIT(2)

#define SI3219X_REG_JMPEN		0x51u
#define SI3219X_JMPEN_ROM_DSP		0x00u

#define SI3219X_REG_EXT98		0x62u
#define SI3219X_REG_USERMODE		0x7eu
#define SI3219X_USERMODE_UNLOCKED	BIT(0)

/* =========================================================================
 * Part IDs & Linefeed States
 * ========================================================================= */

enum si3219x_part_id {
	SI3219X_PART_32194 = 4,
	SI3219X_PART_32192 = 5,
	SI3219X_PART_32195 = 6,
	SI3219X_PART_32193 = 7,
};

enum si3219x_linefeed {
	SI3219X_LF_OPEN       = 0,
	SI3219X_LF_FWD_ACTIVE = 1,
	SI3219X_LF_FWD_OHT    = 2,
	SI3219X_LF_TIP_OPEN   = 3,
	SI3219X_LF_RINGING    = 4,
	SI3219X_LF_REV_ACTIVE = 5,
	SI3219X_LF_REV_OHT    = 6,
	SI3219X_LF_RING_OPEN  = 7,
};

/* =========================================================================
 * Key Indirect 29-bit RAM Addresses & Constants
 * ========================================================================= */

#define SI3219X_RAM_MASK29		0x1fffffffu
#define SI3219X_RAM_SIGN_BIT29		0x10000000u
#define SI3219X_RAM_MAX_POS29		0x0fffffffu

#define SI3219X_RAM_MADC_VBAT		0x0003u
#define SI3219X_RAM_SCRATCH_TEST	0x01c1u
#define SI3219X_RAM_SCRATCH_PATTERN	0x12345678u

#define SI3219X_RAM_RXACGAIN		0x0220u
#define SI3219X_RAM_TXACGAIN		0x0221u
#define SI3219X_RAM_SUPERVISION_TH	0x02eeu
#define SI3219X_RAM_VBATH_EXPECT	0x02ffu
#define SI3219X_RAM_VBATR_EXPECT	0x0300u
#define SI3219X_RAM_IRNG_LIM		0x035cu
#define SI3219X_RAM_TXACGAIN_SAVE	0x038au

#define SI3219X_RAM_DCDC_SS_585		0x0585u
#define SI3219X_RAM_DCDC_SS_596		0x0596u
#define SI3219X_RAM_HVIC_FAULT		0x05dbu
#define SI3219X_RAM_DCDC_CTRL		0x0602u
#define SI3219X_RAM_DCDC_SOFTSTART_CFG	0x0604u
#define SI3219X_RAM_DCDC_STATUS		0x060fu
#define SI3219X_RAM_DCDC_POL		0x0611u
#define SI3219X_RAM_DCDC_CFG613		0x0613u
#define SI3219X_RAM_DCDC_CFG627		0x0627u
#define SI3219X_RAM_DCDC_CFG663		0x0663u

/* DC-DC state machine commands & ROM erratum constant */
#define SI3219X_DCDC_CTRL_SHORT_OFF	0x00300000u
#define SI3219X_DCDC_CTRL_RUN		0x00400000u
#define SI3219X_DCDC_CTRL_SOFTSTART	0x00600000u
#define SI3219X_DCDC_CTRL_INIT		0x00700000u
#define SI3219X_DCDC_CTRL_GRACEFUL_OFF	0x00900000u
#define SI3219X_DCDC_CTRL_OFF_BIT	0x00100000u
#define SI3219X_DCDC_ERRATUM_0604_VAL	0x00700000u

#define SI3219X_VBAT_COUNTS_PER_V	1074000
#define SI3219X_VBAT_5V_COUNTS		0x0051eb82
#define SI3219X_SUPERVISION_POST_INIT	0x00624f00u
#define SI3219X_IRNG_LIM_DEFAULT	0x006c94d7u

/* Nominal AC profile RX/TX gains */
#define SI3219X_RXACGAIN_600R		0x088e0c58u
#define SI3219X_TXACGAIN_600R		0x0121f3f5u
#define SI3219X_RXACGAIN_CN		0x07fffd28u
#define SI3219X_TXACGAIN_CN		0x00ef3a54u
#define SI3219X_RXACGAIN_RAW		0x08000000u
#define SI3219X_TXACGAIN_RAW		0x01000000u

#define SI3219X_GAIN_DB_MIN		(-24)
#define SI3219X_GAIN_DB_MAX		12

/* =========================================================================
 * Inline Hardware Codec & Fixed-Point Gain Helpers
 * ========================================================================= */

static inline __u8 si3219x_spi_ctrl_byte(__u8 ch, bool is_read, bool bcast)
{
	__u8 base;

	if (is_read)
		base = SI3219X_SPI_CMD_READ;
	else if (bcast)
		base = SI3219X_SPI_CMD_BCAST_WRITE;
	else
		base = SI3219X_SPI_CMD_WRITE;

	return (__u8)(base | (((ch) & 0x01u) << SI3219X_SPI_CH_SHIFT));
}

static inline __u8 si3219x_id_part(__u8 raw_id)
{
	return (__u8)((raw_id >> 3) & 0x07u);
}

static inline __u8 si3219x_id_rev(__u8 raw_id)
{
	return (__u8)(raw_id & 0x07u);
}

static inline bool si3219x_id_valid(__u8 raw_id)
{
	__u8 part = si3219x_id_part(raw_id);

	if (raw_id == 0x00u || raw_id == 0xffu)
		return false;
	return part >= SI3219X_PART_32194 && part <= SI3219X_PART_32193;
}

static inline const char *si3219x_part_name(__u8 part)
{
	switch (part) {
	case SI3219X_PART_32192:
		return "Si32192";
	case SI3219X_PART_32193:
		return "Si32193";
	case SI3219X_PART_32194:
		return "Si32194";
	case SI3219X_PART_32195:
		return "Si32195";
	default:
		return "Si3219x";
	}
}

static inline __u8 si3219x_ram_addr_hi(__u16 addr)
{
	return (__u8)((addr >> 3) & 0xe0u);
}

static inline __u8 si3219x_ram_addr_lo(__u16 addr)
{
	return (__u8)(addr & 0xffu);
}

static inline void si3219x_ram_pack_bytes(__u32 val, __u8 out[4])
{
	val &= SI3219X_RAM_MASK29;
	out[0] = (__u8)((val << 3) & 0xf8u);
	out[1] = (__u8)((val >> 5) & 0xffu);
	out[2] = (__u8)((val >> 13) & 0xffu);
	out[3] = (__u8)((val >> 21) & 0xffu);
}

static inline __u32 si3219x_ram_unpack_bytes(const __u8 in[4])
{
	__u32 val = ((__u32)in[0] >> 3) |
		    ((__u32)in[1] << 5) |
		    ((__u32)in[2] << 13) |
		    ((__u32)in[3] << 21);

	return val & SI3219X_RAM_MASK29;
}

static inline __s32 si3219x_ram_sext29(__u32 raw)
{
	raw &= SI3219X_RAM_MASK29;
	if (raw & SI3219X_RAM_SIGN_BIT29)
		return (__s32)(raw | ~SI3219X_RAM_MASK29);
	return (__s32)raw;
}

static inline __s32 si3219x_vbat_raw_to_mv(__u32 raw)
{
	__s64 counts = (__s64)si3219x_ram_sext29(raw);

#ifdef __KERNEL__
	return (__s32)div_s64(counts * 1000LL, SI3219X_VBAT_COUNTS_PER_V);
#else
	return (__s32)((counts * 1000LL) / SI3219X_VBAT_COUNTS_PER_V);
#endif
}

/*
 * Pure-integer fixed-point Q16 dB scaling for positive 29-bit AC gain
 * coefficients (RXACGAIN / TXACGAIN). Clamps gain_db to [-24, +12] dB and
 * saturates the result to SI3219X_RAM_MAX_POS29 to avoid 29-bit sign wrap.
 */
static inline __u32 si3219x_scale_gain_db(__u32 nominal_ram29, __s32 gain_db)
{
	static const __u32 q16_db_lut[SI3219X_GAIN_DB_MAX - SI3219X_GAIN_DB_MIN + 1] = {
		/* -24 dB */   4135u, /* -23 dB */   4640u, /* -22 dB */   5206u,
		/* -21 dB */   5841u, /* -20 dB */   6554u, /* -19 dB */   7353u,
		/* -18 dB */   8250u, /* -17 dB */   9257u, /* -16 dB */  10387u,
		/* -15 dB */  11654u, /* -14 dB */  13076u, /* -13 dB */  14672u,
		/* -12 dB */  16462u, /* -11 dB */  18471u, /* -10 dB */  20724u,
		/*  -9 dB */  23253u, /*  -8 dB */  26090u, /*  -7 dB */  29274u,
		/*  -6 dB */  32846u, /*  -5 dB */  36854u, /*  -4 dB */  41350u,
		/*  -3 dB */  46396u, /*  -2 dB */  52057u, /*  -1 dB */  58409u,
		/*  +0 dB */  65536u, /*  +1 dB */  73533u, /*  +2 dB */  82505u,
		/*  +3 dB */  92572u, /*  +4 dB */ 103868u, /*  +5 dB */ 116541u,
		/*  +6 dB */ 130762u, /*  +7 dB */ 146717u, /*  +8 dB */ 164619u,
		/*  +9 dB */ 184706u, /* +10 dB */ 207243u, /* +11 dB */ 232531u,
		/* +12 dB */ 260904u,
	};
	__u64 scaled;
	__u32 mult;

	if (gain_db < SI3219X_GAIN_DB_MIN)
		gain_db = SI3219X_GAIN_DB_MIN;
	else if (gain_db > SI3219X_GAIN_DB_MAX)
		gain_db = SI3219X_GAIN_DB_MAX;

	if (gain_db == 0)
		return nominal_ram29 & SI3219X_RAM_MAX_POS29;

	mult = q16_db_lut[gain_db - SI3219X_GAIN_DB_MIN];
	scaled = ((__u64)(nominal_ram29 & SI3219X_RAM_MAX_POS29) * (__u64)mult + 32768ULL) >> 16;
	if (scaled > (__u64)SI3219X_RAM_MAX_POS29)
		return SI3219X_RAM_MAX_POS29;
	return (__u32)scaled;
}

#endif /* _SI3219X_HW_H_ */
