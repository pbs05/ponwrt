// SPDX-License-Identifier: GPL-2.0-only
/*
 * Semtech GN28L96/GN28L97 BOSA optical frontend driver for ZX279131
 */

#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/list.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#include "zx279131-xpon-private.h"

#define BOSA_A0_ADDR		0x50
#define BOSA_A2_REG_TEMP	0x60
#define BOSA_A2_REG_STATUS	0x6e
#define BOSA_A2_REG_TABLE	0x7f
#define BOSA_A2_TABLE_VENDOR	0x06
#define BOSA_A2_SOFT_TX_DISABLE	BIT(6)
#define BOSA_A2_RX_LOS		BIT(1)

struct zx_bosa {
	struct device *dev;
	struct i2c_client *client;
	struct list_head list_node;
	struct mutex lock;

	struct gpio_desc *rx_los_gpio;
	struct gpio_desc *tx_power_gpio;
	struct gpio_desc *ben_gpio;

	char vendor_name[17];
	char vendor_pn[17];
	char vendor_rev[5];
	u8 dmt;
	bool a0_valid;
	bool tx_gate_enabled;
};

static LIST_HEAD(zx_bosa_list);
static DEFINE_MUTEX(zx_bosa_list_lock);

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

static int bosa_i2c_write_byte(struct i2c_adapter *adap, u16 addr, u8 reg,
			       u8 val)
{
	u8 data[2] = { reg, val };
	struct i2c_msg msg = {
		.addr = addr,
		.len = sizeof(data),
		.buf = data,
	};
	int ret;

	ret = i2c_transfer(adap, &msg, 1);
	if (ret == 1)
		return 0;
	return ret < 0 ? ret : -EIO;
}

static void bosa_copy_ascii(char *dst, size_t dst_size, const u8 *src,
			    size_t src_len)
{
	size_t n = min(dst_size - 1, src_len);

	memcpy(dst, src, n);
	dst[n] = '\0';
	strim(dst);
}

static int bosa_soft_tx_disable_locked(struct zx_bosa *bosa, bool disable)
{
	u8 val, target;
	int ret;

	/* Hardware TX_DIS (GPIO 48) is active-HIGH physical, active-LOW logical */
	if (bosa->tx_power_gpio)
		gpiod_set_value_cansleep(bosa->tx_power_gpio, !disable);

	ret = bosa_i2c_write_byte(bosa->client->adapter, bosa->client->addr,
				  BOSA_A2_REG_TABLE, BOSA_A2_TABLE_VENDOR);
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
	u8 buf[16];
	int ret;

	ret = bosa_i2c_read(bosa->client->adapter, BOSA_A0_ADDR, 0x14, buf, 16);
	if (ret) {
		dev_warn(bosa->dev, "failed to read A0h VendorName: %d\n", ret);
		strscpy(bosa->vendor_name, "unknown", sizeof(bosa->vendor_name));
		strscpy(bosa->vendor_pn, "unknown", sizeof(bosa->vendor_pn));
		strscpy(bosa->vendor_rev, "-", sizeof(bosa->vendor_rev));
		return;
	}
	bosa_copy_ascii(bosa->vendor_name, sizeof(bosa->vendor_name), buf, 16);

	ret = bosa_i2c_read(bosa->client->adapter, BOSA_A0_ADDR, 0x28, buf, 16);
	if (!ret)
		bosa_copy_ascii(bosa->vendor_pn, sizeof(bosa->vendor_pn), buf,
				16);

	ret = bosa_i2c_read(bosa->client->adapter, BOSA_A0_ADDR, 0x38, buf, 4);
	if (!ret)
		bosa_copy_ascii(bosa->vendor_rev, sizeof(bosa->vendor_rev), buf,
				4);

	ret = bosa_i2c_read(bosa->client->adapter, BOSA_A0_ADDR, 0x5c,
			    &bosa->dmt, 1);
	if (!ret)
		bosa->a0_valid = true;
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
		diag->calibration = ZX_BOSA_CAL_NOT_REQUIRED;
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
	status->gpio_los_raw = bosa->rx_los_gpio ?
				       gpiod_get_value_cansleep(bosa->rx_los_gpio) :
				       -1;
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

	if (client->addr != 0x51)
		return -EINVAL;

	bosa = devm_kzalloc(dev, sizeof(*bosa), GFP_KERNEL);
	if (!bosa)
		return -ENOMEM;

	bosa->dev = dev;
	bosa->client = client;
	mutex_init(&bosa->lock);

	bosa->tx_power_gpio = devm_gpiod_get_optional(dev, "tx-power",
						      GPIOD_OUT_LOW);
	if (IS_ERR(bosa->tx_power_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->tx_power_gpio),
				     "failed to acquire tx-power GPIO\n");

	bosa->rx_los_gpio = devm_gpiod_get_optional(dev, "rx-los", GPIOD_IN);
	if (IS_ERR(bosa->rx_los_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->rx_los_gpio),
				     "failed to acquire rx-los GPIO\n");

	bosa->ben_gpio = devm_gpiod_get_optional(dev, "ben", GPIOD_IN);
	if (IS_ERR(bosa->ben_gpio))
		return dev_err_probe(dev, PTR_ERR(bosa->ben_gpio),
				     "failed to acquire ben GPIO\n");

	/* Keep laser safely disabled during initialization and Stage 1 bringup */
	mutex_lock(&bosa->lock);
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
		 "%s %s (rev %s, DMT 0x%02x) ready: T_raw=%d V_raw=%u rx_los=%d gpio47=%d\n",
		 bosa->vendor_name, bosa->vendor_pn, bosa->vendor_rev,
		 bosa->dmt, diag.temperature, diag.voltage,
		 !sig.signal_present, sig.gpio_los_raw);
	return 0;
}

static void zx_bosa_remove(struct i2c_client *client)
{
	struct zx_bosa *bosa = i2c_get_clientdata(client);

	mutex_lock(&zx_bosa_list_lock);
	list_del_init(&bosa->list_node);
	mutex_unlock(&zx_bosa_list_lock);

	zx_bosa_set_tx_enable(bosa, false);
}

static void zx_bosa_shutdown(struct i2c_client *client)
{
	struct zx_bosa *bosa = i2c_get_clientdata(client);

	zx_bosa_set_tx_enable(bosa, false);
}

static const struct of_device_id zx_bosa_of_match[] = {
	{ .compatible = "semtech,gn28l97" },
	{ .compatible = "semtech,gn28l96" },
	{}
};
MODULE_DEVICE_TABLE(of, zx_bosa_of_match);

static struct i2c_driver zx_bosa_driver = {
	.driver = {
		.name = "zx279131-bosa",
		.of_match_table = zx_bosa_of_match,
	},
	.probe = zx_bosa_probe,
	.remove = zx_bosa_remove,
	.shutdown = zx_bosa_shutdown,
};

int zx_bosa_driver_register(void)
{
	return i2c_add_driver(&zx_bosa_driver);
}

void zx_bosa_driver_unregister(void)
{
	i2c_del_driver(&zx_bosa_driver);
}
