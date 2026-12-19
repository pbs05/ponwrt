// SPDX-License-Identifier: GPL-2.0-only
/*
 * On-die PVT thermal sensor driver for ZTE ZX279132 SoC.
 */

#include <linux/bitops.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/math64.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/thermal.h>

#define ZX_PVT_CTRL		0x00
#define ZX_PVT_CTRL_TEMP_EN	0x307U
#define ZX_PVT_CTRL_VREF_SHIFT	3

#define ZX_PVT_DATA		0x04
#define ZX_PVT_DATA_VALID	BIT(12)
#define ZX_PVT_DATA_MASK	0xfffU

#define ZX_PVT_DEFAULT_COEFF_MULTIPLE	24330U
#define ZX_PVT_DEFAULT_FIXED_FACTOR	10000U
#define ZX_PVT_DEFAULT_FIXED_BIAS	27330000U

struct zx279132_pvt {
	void __iomem *base;
	struct clk *clk;
	struct mutex lock;
	u32 coeff_multiple;
	u32 fixed_factor;
	u32 fixed_bias;
	u32 efuse_t25;
	u32 efuse_t75;
	u32 vref;
};

static int zx279132_pvt_hw_enable(struct zx279132_pvt *pvt, u32 *raw_out)
{
	u32 val;
	int ret;

	val = readl(pvt->base + ZX_PVT_DATA);
	if ((readl(pvt->base + ZX_PVT_CTRL) & ZX_PVT_CTRL_TEMP_EN) ==
	    ZX_PVT_CTRL_TEMP_EN && (val & ZX_PVT_DATA_VALID)) {
		*raw_out = val & ZX_PVT_DATA_MASK;
		return 0;
	}

	writel(0, pvt->base + ZX_PVT_CTRL);
	usleep_range(10000, 15000);

	writel(ZX_PVT_CTRL_TEMP_EN |
	       ((pvt->vref & 0xfU) << ZX_PVT_CTRL_VREF_SHIFT),
	       pvt->base + ZX_PVT_CTRL);
	usleep_range(10000, 15000);

	ret = readl_poll_timeout(pvt->base + ZX_PVT_DATA, val,
				 val & ZX_PVT_DATA_VALID, 1000, 100000);
	if (ret)
		return ret;

	*raw_out = val & ZX_PVT_DATA_MASK;
	return 0;
}

static int zx279132_pvt_raw_to_mc(const struct zx279132_pvt *pvt, u32 raw)
{
	s64 bias;

	if (pvt->efuse_t25 > 0 && pvt->efuse_t75 > pvt->efuse_t25)
		return 25000 + (int)div_s64(
			(s64)((int)raw - (int)pvt->efuse_t25) * 50000LL,
			(s32)(pvt->efuse_t75 - pvt->efuse_t25));

	if (pvt->efuse_t25 > 0) {
		bias = (s64)pvt->efuse_t25 * (s64)pvt->fixed_factor - 681240LL;
		return (int)div_s64(
			((s64)raw * (s64)pvt->fixed_factor - bias) * 1000LL,
			pvt->coeff_multiple) - 2000;
	}

	return (int)div_s64(
		((s64)raw * (s64)pvt->fixed_factor - (s64)pvt->fixed_bias) * 1000LL,
		pvt->coeff_multiple);
}

static int zx279132_pvt_get_temp(struct thermal_zone_device *tz, int *temp)
{
	struct zx279132_pvt *pvt = thermal_zone_device_priv(tz);
	u32 val, raw;
	int ret;

	val = readl(pvt->base + ZX_PVT_DATA);
	if (!(val & ZX_PVT_DATA_VALID)) {
		mutex_lock(&pvt->lock);
		ret = zx279132_pvt_hw_enable(pvt, &raw);
		mutex_unlock(&pvt->lock);
		if (ret)
			return ret;
	} else {
		raw = val & ZX_PVT_DATA_MASK;
	}

	*temp = zx279132_pvt_raw_to_mc(pvt, raw);
	return 0;
}

static const struct thermal_zone_device_ops zx279132_pvt_ops = {
	.get_temp = zx279132_pvt_get_temp,
};

static int zx279132_pvt_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np = dev->of_node;
	struct zx279132_pvt *pvt;
	struct resource *efuse_res;
	struct thermal_zone_device *tz;
	u32 raw = 0;
	int ret;

	pvt = devm_kzalloc(dev, sizeof(*pvt), GFP_KERNEL);
	if (!pvt)
		return -ENOMEM;

	mutex_init(&pvt->lock);

	pvt->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(pvt->base))
		return PTR_ERR(pvt->base);

	efuse_res = platform_get_resource(pdev, IORESOURCE_MEM, 1);
	if (efuse_res && resource_size(efuse_res) >= sizeof(u32)) {
		void __iomem *efuse_base = ioremap(efuse_res->start,
						   resource_size(efuse_res));
		if (efuse_base) {
			u32 efuse_val = readl(efuse_base);

			iounmap(efuse_base);
			pvt->efuse_t25 = efuse_val & 0xfffU;
			pvt->efuse_t75 = (efuse_val >> 12) & 0xfffU;
			if (pvt->efuse_t25 && pvt->efuse_t75)
				pvt->vref = (efuse_val >> 24) & 0xfU;
		}
	}

	pvt->clk = devm_clk_get_optional_enabled(dev, NULL);
	if (IS_ERR(pvt->clk))
		return dev_err_probe(dev, PTR_ERR(pvt->clk),
				     "failed to enable PVT sensor clock\n");

	pvt->coeff_multiple = ZX_PVT_DEFAULT_COEFF_MULTIPLE;
	pvt->fixed_factor = ZX_PVT_DEFAULT_FIXED_FACTOR;
	pvt->fixed_bias = ZX_PVT_DEFAULT_FIXED_BIAS;
	if (np) {
		of_property_read_u32(np, "coeff-multiple", &pvt->coeff_multiple);
		of_property_read_u32(np, "fixed-factor", &pvt->fixed_factor);
		of_property_read_u32(np, "fixed-bias", &pvt->fixed_bias);
	}
	if (!pvt->coeff_multiple)
		pvt->coeff_multiple = ZX_PVT_DEFAULT_COEFF_MULTIPLE;

	ret = zx279132_pvt_hw_enable(pvt, &raw);
	if (ret)
		return dev_err_probe(dev, ret,
				     "failed to initialize PVT temperature sensor\n");

	tz = devm_thermal_of_zone_register(dev, 0, pvt, &zx279132_pvt_ops);
	if (IS_ERR(tz))
		return dev_err_probe(dev, PTR_ERR(tz),
				     "failed to register thermal zone\n");

	dev_info(dev,
		 "ZX279132 PVT sensor registered (raw=0x%x temp=%d mC, efuse t25=%u t75=%u)\n",
		 raw, zx279132_pvt_raw_to_mc(pvt, raw),
		 pvt->efuse_t25, pvt->efuse_t75);

	return 0;
}

static const struct of_device_id zx279132_pvt_of_match[] = {
	{ .compatible = "zte,zx279132-pvt" },
	{ .compatible = "zxic,zx-pvt-sensor" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, zx279132_pvt_of_match);

static struct platform_driver zx279132_pvt_driver = {
	.probe = zx279132_pvt_probe,
	.driver = {
		.name = "zx279132-pvt",
		.of_match_table = zx279132_pvt_of_match,
	},
};
module_platform_driver(zx279132_pvt_driver);

MODULE_DESCRIPTION("ZTE ZX279132 SoC PVT Thermal Sensor Driver");
MODULE_LICENSE("GPL");
