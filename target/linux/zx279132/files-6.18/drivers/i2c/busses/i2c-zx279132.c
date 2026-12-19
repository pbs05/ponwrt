// SPDX-License-Identifier: GPL-2.0-only
/*
 * I2C bus driver for ZTE ZX279132 SoC
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>

#define ZX_I2C_CMD		0x04
#define ZX_I2C_DEV_ADDR_H	0x0c
#define ZX_I2C_DEV_ADDR_L	0x10
#define ZX_I2C_CLK_DIV_FS	0x14
#define ZX_I2C_WR_CTRL		0x1c
#define ZX_I2C_RD_CTRL		0x20
#define ZX_I2C_DATA		0x24
#define ZX_I2C_STATUS		0x28
#define ZX_I2C_TXF_STATUS	0x2c
#define ZX_I2C_RXF_STATUS	0x30

#define ZX_I2C_CMD_IDLE		0x01
#define ZX_I2C_CMD_WR_7BIT	0x41
#define ZX_I2C_CMD_WR_10BIT	0x43
#define ZX_I2C_CMD_RD_7BIT	0x51
#define ZX_I2C_CMD_RD_10BIT	0x53

#define ZX_I2C_CTRL_DEF_VAL	0x1f
#define ZX_I2C_CTRL_FIFO_FLUSH	BIT(7)

#define ZX_I2C_STAT_NACK	BIT(1)
#define ZX_I2C_STAT_ARB_LOST	BIT(2)
#define ZX_I2C_STAT_BUS_ERR	BIT(3)
#define ZX_I2C_STAT_BUSY	BIT(6)
#define ZX_I2C_STAT_CLR		BIT(7)

#define ZX_I2C_FIFO_FULL	BIT(0)
#define ZX_I2C_FIFO_EMPTY	BIT(1)

#define ZX_I2C_FIFO_SIZE	32
#define ZX_I2C_WAIT_RETRIES	3000
#define ZX_I2C_BYTE_RETRIES	200
#define ZX_I2C_DEFAULT_FREQ	100000

struct zx279132_i2c {
	struct i2c_adapter adap;
	struct device *dev;
	void __iomem *base;
	struct clk *wclk;
	struct clk *pclk;
	u32 bus_freq;
};

static int zx279132_i2c_check_init_status(struct zx279132_i2c *i2c)
{
	u32 stat = readl(i2c->base + ZX_I2C_STATUS);
	u32 txf = readl(i2c->base + ZX_I2C_TXF_STATUS);
	u32 rxf = readl(i2c->base + ZX_I2C_RXF_STATUS);

	if (stat & 0x3f)
		return -EIO;
	if ((txf & 0xfc) || !(txf & ZX_I2C_FIFO_EMPTY) || (txf & ZX_I2C_FIFO_FULL))
		return -EIO;
	if ((rxf & 0xfc) || !(rxf & ZX_I2C_FIFO_EMPTY) || (rxf & ZX_I2C_FIFO_FULL))
		return -EIO;
	return 0;
}

static int zx279132_i2c_hw_init(struct zx279132_i2c *i2c)
{
	unsigned long rate;
	u32 div;
	int i, ret;

	clk_disable_unprepare(i2c->wclk);
	udelay(10);
	ret = clk_prepare_enable(i2c->wclk);
	if (ret)
		return ret;
	udelay(10);

	writel(ZX_I2C_CMD_IDLE, i2c->base + ZX_I2C_CMD);

	rate = clk_get_rate(i2c->wclk);
	if (!rate)
		rate = 25000000;
	div = rate / (4 * i2c->bus_freq);
	div = (div > 1) ? (div - 1) : 2;
	if (div < 2)
		div = 2;
	writel(div, i2c->base + ZX_I2C_CLK_DIV_FS);

	writel(ZX_I2C_CTRL_DEF_VAL, i2c->base + ZX_I2C_WR_CTRL);
	writel(ZX_I2C_CTRL_DEF_VAL, i2c->base + ZX_I2C_RD_CTRL);

	for (i = 0; i < 13; i++)
		zx279132_i2c_check_init_status(i2c);

	return 0;
}

static int zx279132_i2c_wait(struct zx279132_i2c *i2c, bool is_read)
{
	int retry;
	u32 stat, fstat;
	int ret;

	for (retry = 0; retry < ZX_I2C_WAIT_RETRIES; retry++) {
		udelay(10);
		stat = readl(i2c->base + ZX_I2C_STATUS);
		if (stat & ZX_I2C_STAT_NACK) {
			ret = -ENXIO;
			goto out_clr;
		}
		if (stat & ZX_I2C_STAT_ARB_LOST) {
			ret = -EAGAIN;
			goto out_clr;
		}
		if (stat & ZX_I2C_STAT_BUS_ERR) {
			ret = -EIO;
			goto out_clr;
		}

		if (is_read) {
			fstat = readl(i2c->base + ZX_I2C_RXF_STATUS);
			if (fstat & ZX_I2C_FIFO_EMPTY)
				continue;
		} else {
			fstat = readl(i2c->base + ZX_I2C_TXF_STATUS);
			if (!(fstat & ZX_I2C_FIFO_EMPTY))
				continue;
		}

		if (stat & ZX_I2C_STAT_BUSY)
			continue;

		writel(ZX_I2C_STAT_CLR, i2c->base + ZX_I2C_STATUS);
		return 0;
	}

	ret = -ETIMEDOUT;
out_clr:
	writel(ZX_I2C_STAT_CLR, i2c->base + ZX_I2C_STATUS);
	return ret;
}

static int zx279132_i2c_read_msg(struct zx279132_i2c *i2c, struct i2c_msg *msg)
{
	u32 addr_l = msg->addr & 0x7f;
	u32 addr_h = (msg->addr >> 7) & 0x7;
	bool tenbit = !!(msg->flags & I2C_M_TEN);
	int ret, i, retry;

	writel(addr_l, i2c->base + ZX_I2C_DEV_ADDR_L);
	writel(addr_h, i2c->base + ZX_I2C_DEV_ADDR_H);
	writel((tenbit && addr_h) ? ZX_I2C_CMD_RD_10BIT : ZX_I2C_CMD_RD_7BIT,
	       i2c->base + ZX_I2C_CMD);

	ret = zx279132_i2c_wait(i2c, true);
	if (ret)
		goto out_idle;

	for (i = 0; i < msg->len; i++) {
		retry = ZX_I2C_BYTE_RETRIES;
		while (readl(i2c->base + ZX_I2C_RXF_STATUS) & ZX_I2C_FIFO_EMPTY) {
			if (--retry == 0) {
				dev_dbg(i2c->dev, "rx fifo empty timeout\n");
				break;
			}
			udelay(10);
		}
		msg->buf[i] = readl(i2c->base + ZX_I2C_DATA) & 0xff;
	}

out_idle:
	writel(ZX_I2C_CMD_IDLE, i2c->base + ZX_I2C_CMD);
	return ret;
}

static int zx279132_i2c_write_msg(struct zx279132_i2c *i2c, struct i2c_msg *msg)
{
	u32 addr_l = msg->addr & 0x7f;
	u32 addr_h = (msg->addr >> 7) & 0x7;
	bool tenbit = !!(msg->flags & I2C_M_TEN);
	int first_chunk = min_t(int, msg->len, ZX_I2C_FIFO_SIZE);
	int i, retry, ret;

	writel(addr_l, i2c->base + ZX_I2C_DEV_ADDR_L);
	writel(addr_h, i2c->base + ZX_I2C_DEV_ADDR_H);

	for (i = 0; i < first_chunk; i++)
		writel(msg->buf[i], i2c->base + ZX_I2C_DATA);

	writel((tenbit && addr_h) ? ZX_I2C_CMD_WR_10BIT : ZX_I2C_CMD_WR_7BIT,
	       i2c->base + ZX_I2C_CMD);

	for (i = first_chunk; i < msg->len; i++) {
		retry = ZX_I2C_BYTE_RETRIES;
		while (readl(i2c->base + ZX_I2C_TXF_STATUS) & ZX_I2C_FIFO_FULL) {
			if (--retry == 0) {
				dev_dbg(i2c->dev, "tx fifo full timeout\n");
				break;
			}
			udelay(10);
		}
		writel(msg->buf[i], i2c->base + ZX_I2C_DATA);
	}

	ret = zx279132_i2c_wait(i2c, false);
	writel(ZX_I2C_CMD_IDLE, i2c->base + ZX_I2C_CMD);
	return ret;
}

static int zx279132_i2c_xfer(struct i2c_adapter *adap, struct i2c_msg *msgs,
			     int num)
{
	struct zx279132_i2c *i2c = i2c_get_adapdata(adap);
	u32 val;
	int i, ret;

	val = readl(i2c->base + ZX_I2C_WR_CTRL) | ZX_I2C_CTRL_FIFO_FLUSH;
	writel(val, i2c->base + ZX_I2C_WR_CTRL);
	val = readl(i2c->base + ZX_I2C_RD_CTRL) | ZX_I2C_CTRL_FIFO_FLUSH;
	writel(val, i2c->base + ZX_I2C_RD_CTRL);

	for (i = 0; i < num; i++) {
		if (msgs[i].flags & I2C_M_RD)
			ret = zx279132_i2c_read_msg(i2c, &msgs[i]);
		else
			ret = zx279132_i2c_write_msg(i2c, &msgs[i]);
		if (ret) {
			writel(ZX_I2C_CMD_IDLE, i2c->base + ZX_I2C_CMD);
			writel(ZX_I2C_STAT_CLR, i2c->base + ZX_I2C_STATUS);
			writel(ZX_I2C_CTRL_DEF_VAL | ZX_I2C_CTRL_FIFO_FLUSH,
			       i2c->base + ZX_I2C_WR_CTRL);
			writel(ZX_I2C_CTRL_DEF_VAL | ZX_I2C_CTRL_FIFO_FLUSH,
			       i2c->base + ZX_I2C_RD_CTRL);
			return ret;
		}
	}

	return num;
}

static u32 zx279132_i2c_func(struct i2c_adapter *adap)
{
	return I2C_FUNC_I2C | I2C_FUNC_10BIT_ADDR | I2C_FUNC_SMBUS_EMUL;
}

static const struct i2c_algorithm zx279132_i2c_algo = {
	.xfer = zx279132_i2c_xfer,
	.functionality = zx279132_i2c_func,
};

static int zx279132_i2c_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct zx279132_i2c *i2c;
	int bus_id, ret;

	i2c = devm_kzalloc(dev, sizeof(*i2c), GFP_KERNEL);
	if (!i2c)
		return -ENOMEM;

	i2c->dev = dev;
	i2c->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(i2c->base))
		return PTR_ERR(i2c->base);

	i2c->wclk = devm_clk_get_enabled(dev, "wclk");
	if (IS_ERR(i2c->wclk))
		i2c->wclk = devm_clk_get_enabled(dev, NULL);
	if (IS_ERR(i2c->wclk))
		return dev_err_probe(dev, PTR_ERR(i2c->wclk),
				     "failed to get wclk\n");

	i2c->pclk = devm_clk_get_optional_enabled(dev, "pclk");
	if (IS_ERR(i2c->pclk))
		return dev_err_probe(dev, PTR_ERR(i2c->pclk),
				     "failed to get pclk\n");

	if (device_property_read_u32(dev, "clock-frequency", &i2c->bus_freq) ||
	    !i2c->bus_freq)
		i2c->bus_freq = ZX_I2C_DEFAULT_FREQ;

	ret = zx279132_i2c_hw_init(i2c);
	if (ret)
		return dev_err_probe(dev, ret, "failed to init I2C controller\n");

	i2c->adap.owner = THIS_MODULE;
	i2c->adap.algo = &zx279132_i2c_algo;
	i2c->adap.dev.parent = dev;
	i2c->adap.dev.of_node = dev->of_node;
	snprintf(i2c->adap.name, sizeof(i2c->adap.name), "zx279132-i2c-%s",
		 dev_name(dev));
	i2c_set_adapdata(&i2c->adap, i2c);

	bus_id = of_alias_get_id(dev->of_node, "i2c");
	i2c->adap.nr = (bus_id >= 0) ? bus_id : -1;

	ret = i2c_add_numbered_adapter(&i2c->adap);
	if (ret)
		return dev_err_probe(dev, ret, "failed to register I2C adapter\n");

	platform_set_drvdata(pdev, i2c);
	dev_info(dev, "ZX279132 I2C adapter i2c-%d registered (%u Hz, wclk %lu Hz)\n",
		 i2c->adap.nr, i2c->bus_freq, clk_get_rate(i2c->wclk));
	return 0;
}

static void zx279132_i2c_remove(struct platform_device *pdev)
{
	struct zx279132_i2c *i2c = platform_get_drvdata(pdev);

	i2c_del_adapter(&i2c->adap);
}

static const struct of_device_id zx279132_i2c_of_match[] = {
	{ .compatible = "zte,zx279132-i2c" },
	{ }
};
MODULE_DEVICE_TABLE(of, zx279132_i2c_of_match);

static struct platform_driver zx279132_i2c_driver = {
	.probe = zx279132_i2c_probe,
	.remove = zx279132_i2c_remove,
	.driver = {
		.name = "zx279132-i2c",
		.of_match_table = zx279132_i2c_of_match,
	},
};
module_platform_driver(zx279132_i2c_driver);

MODULE_DESCRIPTION("ZTE ZX279132 I2C bus controller driver");
MODULE_LICENSE("GPL");
