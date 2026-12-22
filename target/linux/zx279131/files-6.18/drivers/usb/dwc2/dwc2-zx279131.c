// SPDX-License-Identifier: GPL-2.0-only
/*
 * DWC2 USB 2.0 platform glue driver for ZTE ZX279131 SoC
 */

#include <linux/bits.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/io.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

#define ZX_SYSCTRL_BASE		0x10e00000
#define ZX_SYSCTRL_SIZE		0x1000
#define ZX_SYSCTRL_USB2_CFG	0x0098

#define ZX_TOPCRM_BASE		0x10e10000
#define ZX_TOPCRM_SIZE		0x1000
#define ZX_TOPCRM_RST_CTRL	0x0050
#define ZX_TOPCRM_CLK_UNLOCK	0x00fc

#define ZX_USB2_PHY_BASE	0x15100000
#define ZX_USB2_PHY_SIZE	0x1000

struct dwc2_zx279131 {
	struct device *dev;
	struct clk_bulk_data *clks;
	int num_clocks;
};

static void dwc2_zx279131_phy_rmw(void __iomem *base, u32 reg, u32 clear, u32 set)
{
	u32 val = readl(base + reg);

	val &= ~clear;
	val |= set;
	writel(val, base + reg);
	usleep_range(50, 100);
}

static int dwc2_zx279131_hw_init(u32 phy_tune)
{
	void __iomem *topcrm = NULL;
	void __iomem *sysctrl = NULL;
	void __iomem *phy = NULL;
	u32 val;
	int ret = 0;

	/*
	 * TOPCRM and SYSCTRL are shared with PCIe and PON; map temporarily
	 * for reset/PHY setup and unmap immediately so no resource conflicts arise.
	 */
	topcrm = ioremap(ZX_TOPCRM_BASE, ZX_TOPCRM_SIZE);
	sysctrl = ioremap(ZX_SYSCTRL_BASE, ZX_SYSCTRL_SIZE);
	phy = ioremap(ZX_USB2_PHY_BASE, ZX_USB2_PHY_SIZE);
	if (!topcrm || !sysctrl || !phy) {
		ret = -ENOMEM;
		goto out_unmap;
	}

	writel((readl(topcrm + ZX_TOPCRM_CLK_UNLOCK) & BIT(0)) | 0x58,
	       topcrm + ZX_TOPCRM_CLK_UNLOCK);
	usleep_range(50, 100);

	val = readl(topcrm + ZX_TOPCRM_RST_CTRL);
	writel(val | 0x00c00000, topcrm + ZX_TOPCRM_RST_CTRL);
	usleep_range(500, 700);
	writel(val | 0x00c00002, topcrm + ZX_TOPCRM_RST_CTRL);
	usleep_range(500, 700);

	writel(0x160, sysctrl + ZX_SYSCTRL_USB2_CFG);
	usleep_range(5500, 6500);

	val = readl(topcrm + ZX_TOPCRM_RST_CTRL);
	writel(val | 0x01, topcrm + ZX_TOPCRM_RST_CTRL);
	usleep_range(50, 100);
	writel(val | 0x05, topcrm + ZX_TOPCRM_RST_CTRL);
	usleep_range(500, 700);
	writel(val | 0x0d, topcrm + ZX_TOPCRM_RST_CTRL);
	usleep_range(5500, 6500);

	dwc2_zx279131_phy_rmw(phy, 0x00, 0x07, phy_tune & 0x07);
	dwc2_zx279131_phy_rmw(phy, 0x60, 0x00, 0x01);
	dwc2_zx279131_phy_rmw(phy, 0x18, 0x00, 0x03);
	dwc2_zx279131_phy_rmw(phy, 0x14, 0x00, 0x80);
	dwc2_zx279131_phy_rmw(phy, 0x28, 0x00, 0x40);
	dwc2_zx279131_phy_rmw(phy, 0x28, 0xa0, 0x00);
	dwc2_zx279131_phy_rmw(phy, 0x50, 0x60, 0x00);
	dwc2_zx279131_phy_rmw(phy, 0x50, 0x00, 0x80);

out_unmap:
	if (phy)
		iounmap(phy);
	if (sysctrl)
		iounmap(sysctrl);
	if (topcrm)
		iounmap(topcrm);

	return ret;
}

static int dwc2_zx279131_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct dwc2_zx279131 *zx;
	u32 phy_tune = 0;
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

	of_property_read_u32(dev->of_node, "zte,phy-tx-tune", &phy_tune);

	ret = dwc2_zx279131_hw_init(phy_tune);
	if (ret)
		return ret;

	ret = dma_coerce_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;

	ret = of_platform_populate(dev->of_node, NULL, NULL, dev);
	if (ret)
		return dev_err_probe(dev, ret, "failed to populate dwc2 core\n");

	return 0;
}

static void dwc2_zx279131_remove(struct platform_device *pdev)
{
	of_platform_depopulate(&pdev->dev);
}

static const struct of_device_id dwc2_zx279131_of_match[] = {
	{ .compatible = "zte,zx279131-dwc2" },
	{ }
};
MODULE_DEVICE_TABLE(of, dwc2_zx279131_of_match);

static struct platform_driver dwc2_zx279131_driver = {
	.probe = dwc2_zx279131_probe,
	.remove = dwc2_zx279131_remove,
	.driver = {
		.name = "dwc2-zx279131",
		.of_match_table = dwc2_zx279131_of_match,
	},
};
builtin_platform_driver(dwc2_zx279131_driver);
