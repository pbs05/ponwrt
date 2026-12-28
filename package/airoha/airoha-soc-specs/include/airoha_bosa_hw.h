/* SPDX-License-Identifier: GPL-2.0-only */
/* Shared Airoha PON hardware register definitions. */
#ifndef AIROHA_BOSA_HW_H
#define AIROHA_BOSA_HW_H

#ifndef __KERNEL__
#ifndef BIT
#define BIT(x) (1U << (x))
#endif
#endif

/* SIF I2C master registers, relative to AIROHA_SIF_I2C0_BASE (0x1fbf8000). */
#define AIROHA_SIF_REG_SIFMCTL0		0x40U
#define AIROHA_SIF_REG_SIFMCTL1		0x44U
#define AIROHA_SIF_REG_SIFMD0		0x50U
#define AIROHA_SIF_REG_SIFMD1		0x54U
#define AIROHA_SIF_REG_PINTEN		0x5cU
#define AIROHA_SIF_REG_PINTST		0x60U
#define AIROHA_SIF_REG_PINTCL		0x64U

#define AIROHA_SIF_SM0CTL0_ODRAIN	BIT(31)
#define AIROHA_SIF_SM0CTL0_CLK_DIV_MASK	(0xfffU << 16)
#define AIROHA_SIF_SM0CTL0_CLK_DIV_MAX	0xfffU
#define AIROHA_SIF_SM0CTL0_EN		BIT(1)
#define AIROHA_SIF_SM0CTL0_SCL_STRETCH	BIT(0)

#define AIROHA_SIF_SM0CTL1_ACK_MASK	(0xffU << 16)
#define AIROHA_SIF_SM0CTL1_PGLEN_MASK	(0x7U << 8)
#define AIROHA_SIF_SM0CTL1_PGLEN(x)	(((((x) - 1U)) << 8) & AIROHA_SIF_SM0CTL1_PGLEN_MASK)
#define AIROHA_SIF_SM0CTL1_READ		(5U << 4)
#define AIROHA_SIF_SM0CTL1_READ_LAST	(4U << 4)
#define AIROHA_SIF_SM0CTL1_STOP		(3U << 4)
#define AIROHA_SIF_SM0CTL1_WRITE	(2U << 4)
#define AIROHA_SIF_SM0CTL1_START	(1U << 4)
#define AIROHA_SIF_SM0CTL1_MODE_MASK	(0x7U << 4)
#define AIROHA_SIF_SM0CTL1_TRI		BIT(0)

#define AIROHA_SIF_SYS_CLOCK_HZ		20000000U
#define AIROHA_SIF_DEFAULT_FREQ_HZ	100000U
#define AIROHA_SIF_TIMEOUT_US		1000000U

/* SFF-8472 two-wire addresses: A0h = 7-bit 0x50, A2h = 7-bit 0x51. */
#define AIROHA_BOSA_I2C_A0		0x50U
#define AIROHA_BOSA_I2C_A2		0x51U
#define AIROHA_BOSA_A0_VENDOR_NAME	20U
#define AIROHA_BOSA_A0_VENDOR_LEN	16U
#define AIROHA_BOSA_A2_DDMI_BASE	96U
#define AIROHA_BOSA_A2_DDMI_LEN		16U
#define AIROHA_BOSA_A2_STATUS_CTRL	110U
#define AIROHA_BOSA_A2_TX_DISABLE_STATE	BIT(7)
#define AIROHA_BOSA_A2_SOFT_TX_DISABLE	BIT(6)

#ifdef __KERNEL__
#include <linux/types.h>

struct module;

struct airoha_bosa_telemetry {
	s32 temperature_mc;	/* millidegree Celsius */
	u32 voltage_mv;
	u32 bias_ua;
	u32 tx_power_uw;
	u32 rx_power_uw;
	bool tx_disable;
	bool calibration_valid;
	char vendor[16];
};

struct airoha_bosa_ops {
	struct module *owner;
	int (*get_telemetry)(struct airoha_bosa_telemetry *out);
	int (*set_tx_disable)(bool disable);
	bool (*is_calibrated)(void);
};

const struct airoha_bosa_ops *airoha_bosa_get_ops(void);
#endif

#endif /* AIROHA_BOSA_HW_H */
