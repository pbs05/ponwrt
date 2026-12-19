// SPDX-License-Identifier: GPL-2.0-only
/*
 * Semtech GN28L95 BOSA optical frontend driver for ZTE ZX279132 / ZXHN G7615
 */

#include <linux/crc32.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#include "zx279132-xpon-private.h"

#define BOSA_A0_ADDR		0x50
#define BOSA_A2_ADDR		0x51
#define BOSA_A2_REG_TEMP	0x60
#define BOSA_A2_REG_STATUS	0x6e
#define BOSA_A2_REG_PASSWD	0x7b
#define BOSA_A2_REG_TABLE	0x7f
#define BOSA_A2_REG_APPLY	0x88
#define BOSA_A2_REG_94		0x94
#define BOSA_A2_REG_C4		0xc4
#define BOSA_A2_REG_CAL_READY	0xc7
#define BOSA_A2_SOFT_TX_DISABLE	BIT(6)
#define BOSA_A2_RX_LOS		BIT(1)

#define GN28L95_CAL_PAYLOAD_LEN	1024
#define GN28L95_CAL_FULL_LEN	1028
#define GN28L95_FW_PRIMARY	"zte/bob_GN28L95_gpon.bin"
#define GN28L95_FW_FALLBACK	"zte/bob_GN25L95_gpon.bin"
#define GN28L96_FW_PRIMARY	"zte/bob_GN28L96_gpon.bin"
#define GN28L96_A2_REG_APC_EN	0x8d
#define GN28L96_A2_REG_CAL_STS	0x89
#define GN28L96_A2_TABLE_00	0x00
#define GN28L96_A2_TABLE_80	0x80
#define GN28L96_A2_TABLE_81	0x81
#define GN28L96_A2_TABLE_82	0x82
#define GN28L96_A2_TABLE_83	0x83
#define GN28L96_A2_TABLE_84	0x84
#define GN28L96_A2_TABLE_85	0x85
#define GN28L96_A2_TABLE_86	0x86
#define GN28L96_A2_TABLE_ID	0xff

struct zx_bosa {
	struct device *dev;
	struct i2c_client *client;
	struct list_head list_node;
	struct mutex lock;

	struct gpio_desc *pon_power_gpio;
	struct gpio_desc *bob_en_gpio;
	struct gpio_desc *reset_gpio;
	struct gpio_desc *tx_power_gpio;
	struct gpio_desc *rx_sd_gpio;
	struct gpio_desc *rx_los_gpio;
	struct gpio_desc *ben_gpio;

	char vendor_name[17];
	char vendor_pn[17];
	char vendor_rev[5];
	u8 dmt;
	u8 a0_shadow[256];
	bool is_gn28l96;
	bool a0_valid;
	bool tx_gate_enabled;
	enum zx_bosa_cal_state cal_state;
};

static LIST_HEAD(zx_bosa_list);
static DEFINE_MUTEX(zx_bosa_list_lock);

static const u8 gn28l95_mask_a2_lower[128] = {
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x6b,
	0xff, 0xc0, 0xf0, 0xff, 0xff, 0xc0, 0x00, 0x00, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const u8 gn28l95_mask_tbl2[128] = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0x1f, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xc0, 0xff, 0xc0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0xff, 0xff, 0xff, 0x0f, 0xff, 0xff, 0xff, 0xff, 0x7f,
	0xff, 0xff, 0xff, 0xff, 0x80, 0xff, 0x0f, 0x0f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0xff, 0x00, 0x8d, 0xff, 0xff, 0xff, 0xff, 0xe7, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff, 0x00, 0x00, 0xff, 0xff,
};

static const u8 gn28l95_mask_tbl7_8[128] = {
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
};

static const u8 gn28l95_mask_tbl10[128] = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
	0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f,
};

static const u8 gn28l95_mask_tbl9[128] = {
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const u8 gn28l96_mask_a2_lower[128] = {
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x6b,
	0xff, 0xf0, 0x00, 0xff, 0xff, 0xf0, 0xff, 0x00, 0xff, 0xff, 0xf0, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static const u8 gn28l96_mask_a2_upper[128] = {
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xf0, 0x00, 0x00, 0xff, 0xf0, 0x00, 0x00,
};

static const u8 gn28l96_mask_tbl81[128] = {
	0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0x0c, 0xfe, 0xdf, 0x1f, 0x63, 0x0f, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0x01, 0x77, 0x77, 0x77, 0x77, 0xff, 0x77, 0xff, 0xff, 0xff, 0x19, 0xff, 0x0f, 0xff, 0xff, 0xff,
	0x0f, 0xff, 0x0f, 0xff, 0x0f, 0xff, 0xff, 0x1f, 0x00, 0x3f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0xff, 0xf0, 0x00, 0x00, 0xff, 0xf0, 0x00, 0x00,
};

static const u8 gn28l96_mask_tbl82[128] = {
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
	0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff, 0x03, 0xff,
};

static const u8 gn28l96_mask_tbl83[128] = {
	0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff,
	0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff,
	0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff,
	0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff, 0x00, 0xff,
	0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff,
	0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff,
	0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff,
	0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff, 0x01, 0xff,
};

static const u8 gn28l96_mask_tbl84[128] = {
	0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00,
	0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00,
	0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00,
	0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00, 0x3f, 0x00,
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
};

static const u8 gn28l96_mask_tbl85[128] = {
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
	0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00, 0x1f, 0x00,
	0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00,
	0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00,
	0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00,
	0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00, 0x7f, 0x00,
};

static const u8 gn28l96_mask_tbl86[128] = {
	0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00,
	0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00,
	0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00,
	0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00, 0x07, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

static int bosa_i2c_read(struct i2c_adapter *adap, u16 addr, u8 reg, u8 *buf,
			 size_t len)
{
	struct i2c_msg msgs[2] = {
		{
			.addr = addr,
			.len = 1,
			.buf = &reg,
		},
		{
			.addr = addr,
			.flags = I2C_M_RD,
			.len = len,
			.buf = buf,
		},
	};
	int ret;

	ret = i2c_transfer(adap, msgs, ARRAY_SIZE(msgs));
	if (ret == ARRAY_SIZE(msgs))
		return 0;
	return ret < 0 ? ret : -EIO;
}

static int bosa_i2c_write_bytes(struct i2c_adapter *adap, u16 addr, u8 reg,
				const u8 *vals, size_t len)
{
	u8 buf[32];
	struct i2c_msg msg = {
		.addr = addr,
		.len = len + 1,
		.buf = buf,
	};
	int ret;

	if (len + 1 > sizeof(buf))
		return -EINVAL;

	buf[0] = reg;
	memcpy(buf + 1, vals, len);
	ret = i2c_transfer(adap, &msg, 1);
	if (ret == 1)
		return 0;
	return ret < 0 ? ret : -EIO;
}

static int bosa_i2c_write_byte(struct i2c_adapter *adap, u16 addr, u8 reg,
			       u8 val)
{
	return bosa_i2c_write_bytes(adap, addr, reg, &val, 1);
}

static int gn28l95_write_masked(struct i2c_adapter *adap, u16 addr, u8 reg_start,
				const u8 *data, size_t len, const u8 *mask)
{
	size_t i;
	int ret;

	for (i = 0; i < len; i++) {
		if (mask && mask[i] == 0)
			continue;
		ret = bosa_i2c_write_byte(adap, addr, (u8)(reg_start + i),
					  data[i]);
		if (ret)
			return ret;
		usleep_range(300, 400);
	}
	return 0;
}

static int gn28l95_write_table(struct i2c_adapter *adap, u16 addr, u8 table,
			       const u8 *data, const u8 *mask)
{
	int ret;

	ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, table);
	if (ret)
		return ret;
	msleep(20);
	return gn28l95_write_masked(adap, addr, 0x80, data, 128, mask);
}

static int gn28l96_write_masked(struct i2c_adapter *adap, u16 addr, u8 reg_start,
				const u8 *data, size_t len, const u8 *mask)
{
	size_t i;
	int ret;

	for (i = 0; i < len; i++) {
		if (mask && mask[i] == 0)
			continue;
		ret = bosa_i2c_write_byte(adap, addr, (u8)(reg_start + i),
					  data[i]);
		if (ret)
			return ret;
		usleep_range(3000, 3500);
	}
	return 0;
}

static int gn28l96_write_table(struct i2c_adapter *adap, u16 addr, u8 table,
			       const u8 *data, const u8 *mask)
{
	int ret;

	ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, table);
	if (ret)
		return ret;
	usleep_range(5000, 6000);
	return gn28l96_write_masked(adap, addr, 0x80, data, 128, mask);
}

static void bosa_copy_ascii(char *dst, size_t dst_size, const u8 *src,
			    size_t src_len)
{
	size_t n = min(dst_size - 1, src_len);

	memcpy(dst, src, n);
	dst[n] = '\0';
	strim(dst);
}

static void bosa_populate_a0_from_shadow(struct zx_bosa *bosa)
{
	bosa_copy_ascii(bosa->vendor_name, sizeof(bosa->vendor_name),
			bosa->a0_shadow + 0x14, 16);
	bosa_copy_ascii(bosa->vendor_pn, sizeof(bosa->vendor_pn),
			bosa->a0_shadow + 0x28, 16);
	bosa_copy_ascii(bosa->vendor_rev, sizeof(bosa->vendor_rev),
			bosa->a0_shadow + 0x38, 4);
	bosa->dmt = bosa->a0_shadow[0x5c];
	bosa->a0_valid = true;
}

static int gn28l95_load_calibration_locked(struct zx_bosa *bosa)
{
	struct i2c_adapter *adap = bosa->client->adapter;
	u16 addr = bosa->client->addr;
	static const u8 passwd[4] = { 0xff, 0xff, 0xff, 0xff };
	const struct firmware *fw = NULL;
	const char *fw_name = GN28L95_FW_PRIMARY;
	u8 *cal = NULL;
	u8 c7 = 0, old_c4 = 0, st = 0;
	bool fw_valid = false;
	int fw_err = 0;
	int ret;

	ret = request_firmware_direct(&fw, fw_name, bosa->dev);
	if (ret) {
		fw_name = GN28L95_FW_FALLBACK;
		ret = request_firmware_direct(&fw, fw_name, bosa->dev);
	}
	if (ret || !fw) {
		fw_err = ret ? ret : -ENOENT;
	} else if (fw->size == GN28L95_CAL_FULL_LEN) {
		u32 expected = get_unaligned_le32(fw->data +
						  GN28L95_CAL_PAYLOAD_LEN);
		u32 actual = crc32_le(~0U, fw->data, GN28L95_CAL_PAYLOAD_LEN) ^
			     ~0U;

		if (actual != expected) {
			dev_err(bosa->dev,
				"%s CRC32 mismatch (got 0x%08x, expected 0x%08x)\n",
				fw_name, actual, expected);
			fw_err = -EINVAL;
		} else {
			fw_valid = true;
		}
	} else if (fw->size != GN28L95_CAL_PAYLOAD_LEN) {
		dev_err(bosa->dev, "%s invalid size %zu\n", fw_name, fw->size);
		fw_err = -EINVAL;
	} else {
		fw_valid = true;
	}

	if (fw_valid) {
		memcpy(bosa->a0_shadow, fw->data, 256);
		bosa_populate_a0_from_shadow(bosa);
	}

	msleep(10);
	ret = bosa_i2c_write_bytes(adap, addr, BOSA_A2_REG_PASSWD, passwd,
				   sizeof(passwd));
	if (ret) {
		if (fw)
			release_firmware(fw);
		return ret;
	}

	ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x02);
	if (ret) {
		if (fw)
			release_firmware(fw);
		return ret;
	}
	msleep(20);

	ret = bosa_i2c_read(adap, addr, BOSA_A2_REG_CAL_READY, &c7, 1);
	if (ret) {
		if (fw)
			release_firmware(fw);
		return ret;
	}

	if (c7 & BIT(0)) {
		if (fw)
			release_firmware(fw);
		bosa->cal_state = ZX_BOSA_CAL_READY;
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x00);
		return 0;
	}

	if (!fw_valid) {
		bosa->cal_state = fw ? ZX_BOSA_CAL_INVALID : ZX_BOSA_CAL_MISSING;
		if (fw)
			release_firmware(fw);
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x00);
		return fw_err ? fw_err : -ENOENT;
	}

	cal = kmemdup(fw->data, GN28L95_CAL_PAYLOAD_LEN, GFP_KERNEL);
	release_firmware(fw);
	if (!cal) {
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x00);
		return -ENOMEM;
	}

	/* Keep bit6 (Soft TX Disable) from cal[0x16e] clean before write */
	cal[0x16e] &= 0x40;

	/* GN28L95 responds only at 0x51 (A2h); A0h is host-shadowed from cal[0..0xff] */
	ret = gn28l95_write_table(adap, addr, 4, cal + 0x280, NULL);
	if (!ret)
		ret = gn28l95_write_table(adap, addr, 5, cal + 0x300, NULL);
	if (!ret)
		ret = gn28l95_write_table(adap, addr, 6, cal + 0x380, NULL);
	if (!ret)
		ret = gn28l95_write_table(adap, addr, 7, cal + 0x300,
					  gn28l95_mask_tbl7_8);
	if (!ret)
		ret = gn28l95_write_table(adap, addr, 8, cal + 0x280,
					  gn28l95_mask_tbl7_8);
	if (!ret)
		ret = gn28l95_write_table(adap, addr, 9, cal + 0x200,
					  gn28l95_mask_tbl9);
	if (!ret)
		ret = gn28l95_write_table(adap, addr, 10, cal + 0x380,
					  gn28l95_mask_tbl10);
	if (ret)
		goto out_free;

	/* load_A2_LOWER_to_GN25L95 */
	ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x02);
	if (!ret) {
		msleep(20);
		ret = bosa_i2c_read(adap, addr, BOSA_A2_REG_C4, &old_c4, 1);
	}
	if (!ret)
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_C4, 0x00);
	if (!ret)
		ret = gn28l95_write_masked(adap, addr, 0x00, cal + 0x100, 128,
					   gn28l95_mask_a2_lower);
	if (!ret)
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_C4, old_c4);
	if (ret)
		goto out_free;

	/* load_A2_Table_to_GN25L95(2) */
	ret = gn28l95_write_table(adap, addr, 2, cal + 0x200,
				  gn28l95_mask_tbl2);
	if (!ret)
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_94, 0x45);
	if (!ret)
		ret = bosa_i2c_read(adap, addr, BOSA_A2_REG_STATUS, &st, 1);
	if (!ret)
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_STATUS,
					  st | BOSA_A2_SOFT_TX_DISABLE);
	if (!ret) {
		msleep(200);
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x02);
	}
	if (!ret) {
		msleep(20);
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_APPLY, 0x6a);
	}
	if (!ret) {
		msleep(20);
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x00);
	}
	if (!ret) {
		bosa->cal_state = ZX_BOSA_CAL_READY;
		dev_info(bosa->dev, "loaded GN28L95 calibration from %s\n",
			 fw_name);
	}

out_free:
	kfree(cal);
	if (ret) {
		bosa->cal_state = ZX_BOSA_CAL_INVALID;
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x00);
	}
	return ret;
}

static bool bosa_detect_gn28l96_chip(struct zx_bosa *bosa, char *chip_id_out,
				     size_t chip_id_len)
{
	struct i2c_adapter *adap = bosa->client->adapter;
	u16 addr = bosa->client->addr;
	u8 id[8] = { 0 };
	int ret;

	ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
				  GN28L96_A2_TABLE_ID);
	if (ret)
		return false;
	msleep(10);
	ret = bosa_i2c_read(adap, addr, 0x80, id, 7);
	bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, GN28L96_A2_TABLE_00);
	usleep_range(5000, 6000);
	if (ret)
		return false;

	if (chip_id_out && chip_id_len)
		bosa_copy_ascii(chip_id_out, chip_id_len, id, 7);

	return !strncmp(id, "GN28L96", 7) || !strncmp(id, "GN28L97", 7);
}

static int gn28l96_load_calibration_locked(struct zx_bosa *bosa)
{
	struct i2c_adapter *adap = bosa->client->adapter;
	u16 addr = bosa->client->addr;
	static const u8 passwd[4] = { 0xff, 0xff, 0xff, 0xff };
	const struct firmware *fw = NULL;
	const char *fw_name = GN28L96_FW_PRIMARY;
	const char *step = "init";
	char chip_id[16] = { 0 };
	u8 *cal = NULL, *tbl = NULL;
	u8 reg89 = 0, reg87 = 0, st = 0;
	bool fw_valid = false;
	int fw_err = 0;
	size_t i;
	int ret;

	ret = request_firmware_direct(&fw, fw_name, bosa->dev);
	if (ret) {
		fw_name = GN28L95_FW_PRIMARY;
		ret = request_firmware_direct(&fw, fw_name, bosa->dev);
	}
	if (ret || !fw) {
		fw_err = ret ? ret : -ENOENT;
	} else if (fw->size == GN28L95_CAL_FULL_LEN) {
		u32 expected = get_unaligned_le32(fw->data +
						  GN28L95_CAL_PAYLOAD_LEN);
		u32 actual = crc32_le(~0U, fw->data, GN28L95_CAL_PAYLOAD_LEN) ^
			     ~0U;

		if (actual != expected) {
			dev_err(bosa->dev,
				"%s CRC32 mismatch (got 0x%08x, expected 0x%08x)\n",
				fw_name, actual, expected);
			fw_err = -EINVAL;
		} else {
			fw_valid = true;
		}
	} else if (fw->size != GN28L95_CAL_PAYLOAD_LEN) {
		dev_err(bosa->dev, "%s invalid size %zu\n", fw_name, fw->size);
		fw_err = -EINVAL;
	} else {
		fw_valid = true;
	}

	if (fw_valid) {
		memcpy(bosa->a0_shadow, fw->data, 256);
		bosa_populate_a0_from_shadow(bosa);
	}

	msleep(10);
	step = "passwd_unlock";
	ret = bosa_i2c_write_bytes(adap, addr, BOSA_A2_REG_PASSWD, passwd,
				   sizeof(passwd));
	if (ret) {
		dev_warn(bosa->dev, "GN28L96/97 calibration failed at %s: %d\n",
			 step, ret);
		if (fw)
			release_firmware(fw);
		return ret;
	}
	usleep_range(5000, 6000);

	if (bosa_detect_gn28l96_chip(bosa, chip_id, sizeof(chip_id)))
		dev_info(bosa->dev, "detected BOSA chip ID %s\n", chip_id);

	step = "select_tbl81_status";
	ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
				  GN28L96_A2_TABLE_81);
	if (ret) {
		dev_warn(bosa->dev, "GN28L96/97 calibration failed at %s: %d\n",
			 step, ret);
		if (fw)
			release_firmware(fw);
		return ret;
	}
	msleep(10);

	step = "read_cal_status";
	ret = bosa_i2c_read(adap, addr, GN28L96_A2_REG_CAL_STS, &reg89, 1);
	if (ret) {
		dev_warn(bosa->dev, "GN28L96/97 calibration failed at %s: %d\n",
			 step, ret);
		if (fw)
			release_firmware(fw);
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
				    GN28L96_A2_TABLE_00);
		return ret;
	}

	if (!(reg89 & BIT(0))) {
		if (fw)
			release_firmware(fw);
		goto enable_apc;
	}

	if (!fw_valid) {
		bosa->cal_state = fw ? ZX_BOSA_CAL_INVALID : ZX_BOSA_CAL_MISSING;
		if (fw)
			release_firmware(fw);
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
				    GN28L96_A2_TABLE_00);
		return fw_err ? fw_err : -ENOENT;
	}

	cal = kmemdup(fw->data, GN28L95_CAL_PAYLOAD_LEN, GFP_KERNEL);
	release_firmware(fw);
	tbl = kmalloc(128, GFP_KERNEL);
	if (!cal || !tbl) {
		kfree(cal);
		kfree(tbl);
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
				    GN28L96_A2_TABLE_00);
		return -ENOMEM;
	}

	/* Keep bit6 (Soft TX Disable) from cal[0x16e] clean before write */
	cal[0x16e] &= 0x40;

	/* GN28L96/97 BOB responds only at 0x51; A0h is host-shadowed from fw->data */
	step = "write_tbl82";
	ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_82,
				  cal + 0x300, gn28l96_mask_tbl82);
	if (!ret) {
		step = "write_tbl83";
		ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_83,
					  cal + 0x380, gn28l96_mask_tbl83);
	}
	if (!ret) {
		step = "write_tbl84";
		memcpy(tbl, cal + 0x300, 128);
		for (i = 0; i < 128; i += 2)
			tbl[i] >>= 2;
		ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_84,
					  tbl, gn28l96_mask_tbl84);
	}
	if (!ret) {
		step = "write_tbl85";
		memcpy(tbl, cal + 0x380, 128);
		for (i = 64; i < 128; i += 2)
			tbl[i] >>= 1;
		ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_85,
					  tbl, gn28l96_mask_tbl85);
	}
	if (!ret) {
		step = "write_tbl86";
		memcpy(tbl, cal + 0x380, 128);
		for (i = 0; i < 64; i += 2)
			tbl[i] >>= 5;
		ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_86,
					  tbl, gn28l96_mask_tbl86);
	}
	if (!ret) {
		step = "write_a2_lower";
		ret = gn28l96_write_masked(adap, addr, 0x00, cal + 0x100, 128,
					   gn28l96_mask_a2_lower);
	}
	if (!ret) {
		step = "write_tbl81";
		ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_81,
					  cal + 0x280, gn28l96_mask_tbl81);
	}
	if (!ret) {
		step = "write_tbl80";
		ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_80,
					  cal + 0x200, NULL);
	}
	if (!ret) {
		step = "write_a1";
		ret = bosa_i2c_write_byte(adap, addr, 0xa1, 0x00);
		if (!ret)
			usleep_range(3000, 3500);
	}
	if (!ret) {
		step = "write_tbl00";
		ret = gn28l96_write_table(adap, addr, GN28L96_A2_TABLE_00,
					  cal + 0x180, gn28l96_mask_a2_upper);
	}
	if (!ret) {
		step = "read_status_6e";
		ret = bosa_i2c_read(adap, addr, BOSA_A2_REG_STATUS, &st, 1);
	}
	if (!ret) {
		step = "set_soft_tx_disable";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_STATUS,
					  st | BOSA_A2_SOFT_TX_DISABLE);
	}
	if (!ret) {
		msleep(200);
		step = "clear_soft_tx_disable";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_STATUS,
					  st & ~BOSA_A2_SOFT_TX_DISABLE);
	}
	if (!ret) {
		usleep_range(5000, 6000);
		step = "select_tbl81_apply";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
					  GN28L96_A2_TABLE_81);
	}
	if (!ret) {
		usleep_range(5000, 6000);
		step = "write_apply_6a";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_APPLY, 0x6a);
	}
	if (!ret) {
		msleep(20);
		step = "select_tbl02";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE, 0x02);
	}
	if (!ret) {
		usleep_range(5000, 6000);
		step = "select_tbl80_check";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
					  GN28L96_A2_TABLE_80);
	}
	if (!ret) {
		usleep_range(5000, 6000);
		step = "read_tbl80_reg87";
		ret = bosa_i2c_read(adap, addr, 0x87, &reg87, 1);
	}
	if (!ret) {
		usleep_range(5000, 6000);
		if (reg87 & BIT(5)) {
			step = "clear_bit5_apc_off";
			ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
						  GN28L96_A2_TABLE_81);
			if (!ret) {
				usleep_range(5000, 6000);
				ret = bosa_i2c_write_byte(adap, addr,
							  GN28L96_A2_REG_APC_EN,
							  0x00);
			}
			if (!ret) {
				usleep_range(5000, 6000);
				step = "clear_tbl80_reg87_bit5";
				ret = bosa_i2c_write_byte(adap, addr,
							  BOSA_A2_REG_TABLE,
							  GN28L96_A2_TABLE_80);
			}
			if (!ret) {
				usleep_range(5000, 6000);
				ret = bosa_i2c_write_byte(adap, addr, 0x87,
							  reg87 & ~BIT(5));
			}
			if (!ret) {
				usleep_range(5000, 6000);
				step = "clear_bit5_apc_on";
				ret = bosa_i2c_write_byte(adap, addr,
							  BOSA_A2_REG_TABLE,
							  GN28L96_A2_TABLE_81);
			}
			if (!ret) {
				usleep_range(5000, 6000);
				ret = bosa_i2c_write_byte(adap, addr,
							  GN28L96_A2_REG_APC_EN,
							  0x01);
			}
			if (!ret)
				usleep_range(5000, 6000);
		}
	}
	if (!ret) {
		step = "select_tbl00_post_cal";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
					  GN28L96_A2_TABLE_00);
	}
	if (!ret)
		usleep_range(5000, 6000);

	kfree(cal);
	kfree(tbl);
	if (ret) {
		dev_warn(bosa->dev, "GN28L96/97 calibration failed at %s: %d\n",
			 step, ret);
		bosa->cal_state = ZX_BOSA_CAL_INVALID;
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
				    GN28L96_A2_TABLE_00);
		return ret;
	}

	dev_info(bosa->dev, "loaded %s calibration from %s\n",
		 chip_id[0] ? chip_id : "GN28L96/97", fw_name);

enable_apc:
	step = "enable_apc_passwd";
	ret = bosa_i2c_write_bytes(adap, addr, BOSA_A2_REG_PASSWD, passwd,
				   sizeof(passwd));
	if (!ret) {
		usleep_range(5000, 6000);
		step = "enable_apc_tbl81";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
					  GN28L96_A2_TABLE_81);
	}
	if (!ret) {
		msleep(10);
		step = "enable_apc_8d";
		ret = bosa_i2c_write_byte(adap, addr, GN28L96_A2_REG_APC_EN,
					  0x01);
	}
	if (!ret) {
		msleep(10);
		step = "enable_apc_tbl00";
		ret = bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
					  GN28L96_A2_TABLE_00);
	}
	if (!ret)
		msleep(20);
	if (ret) {
		dev_warn(bosa->dev, "GN28L96/97 calibration failed at %s: %d\n",
			 step, ret);
		bosa->cal_state = ZX_BOSA_CAL_INVALID;
		bosa_i2c_write_byte(adap, addr, BOSA_A2_REG_TABLE,
				    GN28L96_A2_TABLE_00);
		return ret;
	}

	bosa->cal_state = ZX_BOSA_CAL_READY;
	return 0;
}

static int bosa_soft_tx_disable_locked(struct zx_bosa *bosa, bool disable)
{
	u8 val, target;
	int ret;

	/* OP_TXPOWER_ON (GPIO 34): active-HIGH enables optical TX power */
	if (bosa->tx_power_gpio)
		gpiod_set_value_cansleep(bosa->tx_power_gpio, !disable);

	ret = bosa_i2c_write_byte(bosa->client->adapter, bosa->client->addr,
				  BOSA_A2_REG_TABLE, 0x00);
	if (ret)
		return ret;

	ret = bosa_i2c_read(bosa->client->adapter, bosa->client->addr,
			    BOSA_A2_REG_STATUS, &val, 1);
	if (ret)
		return ret;

	target = disable ? (val | BOSA_A2_SOFT_TX_DISABLE) :
			   (val & ~BOSA_A2_SOFT_TX_DISABLE);
	ret = bosa_i2c_write_byte(bosa->client->adapter, bosa->client->addr,
				  BOSA_A2_REG_STATUS, target);
	if (ret)
		return ret;
	usleep_range(2000, 3000);
	bosa->tx_gate_enabled = !disable;
	return 0;
}

static void bosa_read_a0_locked(struct zx_bosa *bosa)
{
	if (!bosa->a0_valid) {
		strscpy(bosa->vendor_name, "ZTE", sizeof(bosa->vendor_name));
		strscpy(bosa->vendor_pn, bosa->is_gn28l96 ? "GN28L97" : "GN28L95",
			sizeof(bosa->vendor_pn));
		strscpy(bosa->vendor_rev, "1.0", sizeof(bosa->vendor_rev));
		bosa->dmt = 0x68;
	}
}

int zx_bosa_get_diagnostics(struct zx_bosa *bosa,
			    struct zx_bosa_diagnostics *diag)
{
	u8 raw[10];
	u8 status = 0;
	int ret;

	memset(diag, 0, sizeof(*diag));
	if (!bosa)
		return -ENODEV;

	mutex_lock(&bosa->lock);
	ret = bosa_i2c_read(bosa->client->adapter, bosa->client->addr,
			    BOSA_A2_REG_TEMP, raw, sizeof(raw));
	if (!ret) {
		memcpy(diag->raw_ddm, raw, sizeof(raw));
		diag->temperature = (s16)get_unaligned_be16(raw);
		diag->voltage = get_unaligned_be16(raw + 2);
		diag->tx_bias = get_unaligned_be16(raw + 4);
		diag->tx_power = get_unaligned_be16(raw + 6);
		diag->rx_power = get_unaligned_be16(raw + 8);
		diag->valid = ZX_BOSA_DIAG_TEMP | ZX_BOSA_DIAG_VOLT |
			      ZX_BOSA_DIAG_TX_BIAS | ZX_BOSA_DIAG_TX_POWER |
			      ZX_BOSA_DIAG_RX_POWER;
		bosa_i2c_read(bosa->client->adapter, bosa->client->addr,
			      BOSA_A2_REG_STATUS, &status, 1);
		diag->status_6e = status;
		diag->calibration = bosa->cal_state;
		diag->tx_gate_enabled = bosa->tx_gate_enabled;
		strscpy(diag->vendor_name, bosa->vendor_name,
			sizeof(diag->vendor_name));
		strscpy(diag->vendor_pn, bosa->vendor_pn,
			sizeof(diag->vendor_pn));
		strscpy(diag->vendor_rev, bosa->vendor_rev,
			sizeof(diag->vendor_rev));
		diag->dmt = bosa->dmt;
	}
	mutex_unlock(&bosa->lock);
	return ret;
}

int zx_bosa_get_signal_status(struct zx_bosa *bosa,
			      struct zx_bosa_signal_status *status)
{
	u8 reg_val = 0;
	int ret;

	memset(status, 0, sizeof(*status));
	if (!bosa)
		return -ENODEV;

	mutex_lock(&bosa->lock);
	ret = bosa_i2c_read(bosa->client->adapter, bosa->client->addr,
			    BOSA_A2_REG_STATUS, &reg_val, 1);
	status->a2_status = reg_val;
	if (bosa->rx_sd_gpio)
		status->gpio_los_raw = gpiod_get_value_cansleep(bosa->rx_sd_gpio);
	else if (bosa->rx_los_gpio)
		status->gpio_los_raw = gpiod_get_value_cansleep(bosa->rx_los_gpio);
	else
		status->gpio_los_raw = -1;
	status->gpio_tx_power = bosa->tx_power_gpio ?
					gpiod_get_value_cansleep(bosa->tx_power_gpio) :
					-1;
	status->gpio_ben = bosa->ben_gpio ?
				   gpiod_get_value_cansleep(bosa->ben_gpio) :
				   -1;
	if (!ret) {
		status->signal_valid = true;
		status->signal_present = !(reg_val & BOSA_A2_RX_LOS);
	}
	mutex_unlock(&bosa->lock);
	return ret;
}

int zx_bosa_set_tx_enable(struct zx_bosa *bosa, bool enable)
{
	int ret;

	if (!bosa)
		return -ENODEV;

	mutex_lock(&bosa->lock);
	ret = bosa_soft_tx_disable_locked(bosa, !enable);
	mutex_unlock(&bosa->lock);
	return ret;
}

struct zx_bosa *zx_bosa_get(struct device *consumer, const char *phandle_name)
{
	struct device_node *np;
	struct zx_bosa *bosa, *found = NULL;

	np = of_parse_phandle(consumer->of_node, phandle_name, 0);
	if (!np)
		return ERR_PTR(-ENODEV);

	mutex_lock(&zx_bosa_list_lock);
	list_for_each_entry(bosa, &zx_bosa_list, list_node) {
		if (bosa->dev->of_node == np) {
			get_device(bosa->dev);
			found = bosa;
			break;
		}
	}
	mutex_unlock(&zx_bosa_list_lock);
	of_node_put(np);

	return found ? found : ERR_PTR(-EPROBE_DEFER);
}

void zx_bosa_put(struct zx_bosa *bosa)
{
	if (bosa)
		put_device(bosa->dev);
}

struct device *zx_bosa_device(struct zx_bosa *bosa)
{
	return bosa ? bosa->dev : NULL;
}

static int zx_bosa_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct zx_bosa *bosa;
	struct zx_bosa_diagnostics diag;
	struct zx_bosa_signal_status sig;
	int ret;

	if (client->addr != BOSA_A2_ADDR)
		return -EINVAL;

	bosa = devm_kzalloc(dev, sizeof(*bosa), GFP_KERNEL);
	if (!bosa)
		return -ENOMEM;

	bosa->dev = dev;
	bosa->client = client;
	bosa->cal_state = ZX_BOSA_CAL_UNKNOWN;
	mutex_init(&bosa->lock);

	bosa->pon_power_gpio = devm_gpiod_get_optional(dev, "pon-power",
						       GPIOD_OUT_HIGH);
	if (IS_ERR(bosa->pon_power_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->pon_power_gpio),
				     "failed to acquire pon-power GPIO\n");

	bosa->bob_en_gpio = devm_gpiod_get_optional(dev, "bob-en",
						    GPIOD_OUT_HIGH);
	if (IS_ERR(bosa->bob_en_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->bob_en_gpio),
				     "failed to acquire bob-en GPIO\n");

	/* Deassert active-low reset if held */
	bosa->reset_gpio = devm_gpiod_get_optional(dev, "reset",
						   GPIOD_OUT_LOW);
	if (IS_ERR(bosa->reset_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->reset_gpio),
				     "failed to acquire reset GPIO\n");

	if (bosa->pon_power_gpio || bosa->bob_en_gpio || bosa->reset_gpio)
		msleep(20);

	bosa->tx_power_gpio = devm_gpiod_get_optional(dev, "tx-power",
						      GPIOD_OUT_LOW);
	if (IS_ERR(bosa->tx_power_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->tx_power_gpio),
				     "failed to acquire tx-power GPIO\n");

	bosa->rx_sd_gpio = devm_gpiod_get_optional(dev, "rx-sd", GPIOD_IN);
	if (IS_ERR(bosa->rx_sd_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->rx_sd_gpio),
				     "failed to acquire rx-sd GPIO\n");

	bosa->rx_los_gpio = devm_gpiod_get_optional(dev, "rx-los", GPIOD_IN);
	if (IS_ERR(bosa->rx_los_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->rx_los_gpio),
				     "failed to acquire rx-los GPIO\n");

	bosa->ben_gpio = devm_gpiod_get_optional(dev, "ben", GPIOD_IN);
	if (IS_ERR(bosa->ben_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->ben_gpio),
				     "failed to acquire ben GPIO\n");

	bosa->is_gn28l96 = of_device_is_compatible(dev->of_node, "semtech,gn28l97") ||
			   of_device_is_compatible(dev->of_node, "semtech,gn28l96");

	mutex_lock(&bosa->lock);
	if (!bosa->is_gn28l96 && bosa_detect_gn28l96_chip(bosa, NULL, 0))
		bosa->is_gn28l96 = true;
	ret = bosa->is_gn28l96 ? gn28l96_load_calibration_locked(bosa) :
				 gn28l95_load_calibration_locked(bosa);
	if (ret)
		dev_warn(dev, "BOSA %s calibration load failed: %d\n",
			 bosa->is_gn28l96 ? "GN28L96/97" : "GN28L95", ret);

	ret = bosa_soft_tx_disable_locked(bosa, true);
	if (!ret)
		bosa_read_a0_locked(bosa);
	mutex_unlock(&bosa->lock);
	if (ret)
		return dev_err_probe(dev, ret,
				     "failed to communicate with BOSA A2h@0x%02x\n",
				     client->addr);

	ret = zx_bosa_get_diagnostics(bosa, &diag);
	if (ret)
		return dev_err_probe(dev, ret, "failed to read BOSA DDM\n");
	zx_bosa_get_signal_status(bosa, &sig);

	i2c_set_clientdata(client, bosa);
	mutex_lock(&zx_bosa_list_lock);
	list_add_tail(&bosa->list_node, &zx_bosa_list);
	mutex_unlock(&zx_bosa_list_lock);

	dev_info(dev,
		 "%s %s (rev %s, DMT 0x%02x, cal=%d) ready: T_raw=%d V_raw=%u rx_los=%d rx_sd=%d\n",
		 bosa->vendor_name, bosa->vendor_pn, bosa->vendor_rev,
		 bosa->dmt, diag.calibration, diag.temperature, diag.voltage,
		 !sig.signal_present, sig.gpio_los_raw);
	return 0;
}

static void zx_bosa_remove(struct i2c_client *client)
{
	struct zx_bosa *bosa = i2c_get_clientdata(client);

	mutex_lock(&zx_bosa_list_lock);
	list_del_init(&bosa->list_node);
	mutex_unlock(&zx_bosa_list_lock);

	mutex_lock(&bosa->lock);
	bosa_soft_tx_disable_locked(bosa, true);
	mutex_unlock(&bosa->lock);
}

static const struct of_device_id zx_bosa_of_match[] = {
	{ .compatible = "semtech,gn28l95" },
	{ .compatible = "semtech,gn28l97" },
	{ .compatible = "semtech,gn28l96" },
	{}
};
MODULE_DEVICE_TABLE(of, zx_bosa_of_match);

static const struct i2c_device_id zx_bosa_id[] = {
	{ "gn28l95" },
	{ "gn28l97" },
	{ "gn28l96" },
	{}
};
MODULE_DEVICE_TABLE(i2c, zx_bosa_id);

static struct i2c_driver zx_bosa_driver = {
	.driver = {
		.name = "zx279132-bosa",
		.of_match_table = zx_bosa_of_match,
	},
	.probe = zx_bosa_probe,
	.remove = zx_bosa_remove,
	.id_table = zx_bosa_id,
};

int zx_bosa_driver_register(void)
{
	return i2c_add_driver(&zx_bosa_driver);
}

void zx_bosa_driver_unregister(void)
{
	i2c_del_driver(&zx_bosa_driver);
}
