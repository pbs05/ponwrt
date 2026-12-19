// SPDX-License-Identifier: GPL-2.0-only
/*
 * DWC3 USB 3.0 platform glue driver for ZTE ZX279131 SoC
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/io.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

#define ZX_TOPCRM_BASE		0x10e10000
#define ZX_TOPCRM_SIZE		0x1000
#define ZX_TOPCRM_RST_CTRL	0x0050
#define ZX_TOPCRM_USB3_RST_MASK	0x70

#define ZX_DWC3_BASE		0x16000000
#define ZX_DWC3_SIZE		0x10000
#define ZX_DWC3_GCTL		0xc110
#define ZX_DWC3_GUSB2PHYCFG0	0xc200
#define ZX_DWC3_GUSB3PIPECTL0	0xc2c0

struct dwc3_zx279131 {
	struct device *dev;
	struct clk_bulk_data *clks;
	int num_clocks;
};

static int dwc3_zx279131_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct dwc3_zx279131 *zx;
	void __iomem *topcrm;
	void __iomem *dwc3_base;
	u32 val;
	int ret;

	zx = devm_kzalloc(dev, sizeof(*zx), GFP_KERNEL);
	if (!zx)
		return -ENOMEM;

	zx->dev = dev;
	platform_set_drvdata(pdev, zx);

	ret = devm_clk_bulk_get_all_enabled(dev, &zx->clks);
	if (ret < 0)
		return dev_err_probe(dev, ret, "failed to enable clocks\n");
	zx->num_clocks = ret;

	/*
	 * TOPCRM is shared with ethernet and PCIe; map without claiming an
	 * exclusive resource and deassert USB3/PHY resets if not already done
	 * by U-Boot.
	 */
	topcrm = devm_ioremap(dev, ZX_TOPCRM_BASE, ZX_TOPCRM_SIZE);
	if (!topcrm)
		return -ENOMEM;

	val = readl(topcrm + ZX_TOPCRM_RST_CTRL);
	if ((val & ZX_TOPCRM_USB3_RST_MASK) != ZX_TOPCRM_USB3_RST_MASK) {
		val |= 0x40;
		writel(val, topcrm + ZX_TOPCRM_RST_CTRL);
		usleep_range(1600, 2000);

		val |= 0x10;
		writel(val, topcrm + ZX_TOPCRM_RST_CTRL);
		usleep_range(5000, 6000);

		val |= 0x20;
		writel(val, topcrm + ZX_TOPCRM_RST_CTRL);
	}

	msleep(10);

	ret = dma_coerce_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	/*
	 * Pre-configure DWC3 PHY/global registers before populating child
	 * snps,dwc3, then unmap immediately so child probe can claim the
	 * register range cleanly.
	 */
	dwc3_base = ioremap(ZX_DWC3_BASE, ZX_DWC3_SIZE);
	if (!dwc3_base)
		return -ENOMEM;

	writel(0x00102400, dwc3_base + ZX_DWC3_GUSB2PHYCFG0);
	writel(0x010c0002, dwc3_base + ZX_DWC3_GUSB3PIPECTL0);
	writel(0x30c01008, dwc3_base + ZX_DWC3_GCTL);
	iounmap(dwc3_base);

	ret = of_platform_populate(dev->of_node, NULL, NULL, dev);
	if (ret)
		return dev_err_probe(dev, ret, "failed to populate dwc3 core\n");

	return 0;
}

static void dwc3_zx279131_remove(struct platform_device *pdev)
{
	of_platform_depopulate(&pdev->dev);
}

static const struct of_device_id dwc3_zx279131_of_match[] = {
	{ .compatible = "zte,zx279131-dwc3" },
	{ }
};
MODULE_DEVICE_TABLE(of, dwc3_zx279131_of_match);

static struct platform_driver dwc3_zx279131_driver = {
	.probe = dwc3_zx279131_probe,
	.remove = dwc3_zx279131_remove,
	.driver = {
		.name = "dwc3-zx279131",
		.of_match_table = dwc3_zx279131_of_match,
	},
};
builtin_platform_driver(dwc3_zx279131_driver);
