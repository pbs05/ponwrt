// SPDX-License-Identifier: GPL-2.0
/*
 * PCIe host controller driver for ZTE ZX279131 SoC
 */

#include <linux/delay.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/pci.h>
#include <linux/platform_device.h>
#include <linux/spinlock.h>
#include <linux/types.h>

#include "pcie-designware.h"

#define ZX_SYSCTRL_BASE		0x10e00000
#define ZX_SYSCTRL_SIZE		0x1000
#define ZX_TOPCRM_BASE		0x10e10000
#define ZX_TOPCRM_SIZE		0x1000
#define ZX_PINMUX_BASE		0x10e20000
#define ZX_PINMUX_SIZE		0x1000
#define ZX_CCI_BASE		0x01900000
#define ZX_CCI_SIZE		0x5000

#define ZX_CCI_STATUS		0x000c
#define ZX_CCI_S3_SNOOP		0x4000

#define ZX_SYSCTRL_P0_CTRL0	0x0040
#define ZX_SYSCTRL_P0_CTRL1	0x0044
#define ZX_SYSCTRL_P1_CTRL0	0x0048
#define ZX_SYSCTRL_P1_CTRL1	0x004c
#define ZX_SYSCTRL_P0_COHERENT	0x0050
#define ZX_SYSCTRL_P1_COHERENT	0x0054

#define ZX_TOPCRM_MISC_CTRL	0x0024
#define ZX_TOPCRM_RST_CTRL	0x0050
#define ZX_TOPCRM_CLK_CTRL	0x0064

#define ZX_PINMUX_PCIE		0x0010

#define ZX_PHY_CTRL0		0x0000
#define ZX_PHY_LTSSM_STATUS	0x00dc
#define ZX_PHY_LTSSM_SHIFT	17
#define ZX_PHY_LTSSM_MASK	0x3f
#define ZX_PHY_LTSSM_L0		0x11

struct zx279131_pcie {
	struct dw_pcie pci;
	void __iomem *phy;
	void __iomem *sysctrl;
	void __iomem *topcrm;
	void __iomem *pinmux;
	void __iomem *cci;
	u32 port_id;
};

#define to_zx279131_pcie(x) container_of((x), struct zx279131_pcie, pci)

static DEFINE_SPINLOCK(zx279131_pcie_lock);
static bool zx279131_cci_done;

static void zx279131_rmw(void __iomem *addr, u32 clear, u32 set)
{
	unsigned long flags;
	u32 val;

	spin_lock_irqsave(&zx279131_pcie_lock, flags);
	val = readl(addr);
	val &= ~clear;
	val |= set;
	writel(val, addr);
	spin_unlock_irqrestore(&zx279131_pcie_lock, flags);
}

static void zx279131_enable_cci(struct zx279131_pcie *zp)
{
	unsigned long flags;
	bool need_wait = false;
	int i;

	spin_lock_irqsave(&zx279131_pcie_lock, flags);
	if (!zx279131_cci_done) {
		writel(0x3, zp->cci + ZX_CCI_S3_SNOOP);
		zx279131_cci_done = true;
		need_wait = true;
	}
	spin_unlock_irqrestore(&zx279131_pcie_lock, flags);

	if (!need_wait)
		return;

	writel(0x20, zp->sysctrl + 0x58);
	writel(0x20, zp->sysctrl + 0x5c);
	writel(0x20, zp->sysctrl + 0x60);
	writel(0x20, zp->sysctrl + 0x64);
	writel(0x20, zp->sysctrl + 0x70);
	writel(0x20, zp->sysctrl + 0x74);

	for (i = 0; i < 1000; i++) {
		if (!(readl(zp->cci + ZX_CCI_STATUS) & BIT(0)))
			return;
		udelay(10);
	}
	dev_warn(zp->pci.dev, "CCI-400 S3 status wait timed out\n");
}

static bool zx279131_pcie_link_up(struct dw_pcie *pci)
{
	struct zx279131_pcie *zp = to_zx279131_pcie(pci);
	u32 val = readl(zp->phy + ZX_PHY_LTSSM_STATUS);

	return ((val >> ZX_PHY_LTSSM_SHIFT) & ZX_PHY_LTSSM_MASK) == ZX_PHY_LTSSM_L0;
}

static int zx279131_pcie_start_link(struct dw_pcie *pci)
{
	struct zx279131_pcie *zp = to_zx279131_pcie(pci);
	u32 val;

	val = readl(zp->phy + ZX_PHY_CTRL0);
	writel(val | BIT(5), zp->phy + ZX_PHY_CTRL0);

	if (pci->max_link_speed == 1) {
		u32 lctl2 = dw_pcie_readl_dbi(pci, 0xa0);
		u32 lctl;

		dw_pcie_writel_dbi(pci, 0xa0, (lctl2 & ~0xfU) | 1);
		lctl = dw_pcie_readl_dbi(pci, 0x80);
		dw_pcie_writel_dbi(pci, 0x80, lctl | BIT(5));
	}

	return 0;
}

static int zx279131_pcie_host_init(struct dw_pcie_rp *pp)
{
	struct dw_pcie *pci = to_dw_pcie_from_pp(pp);
	struct zx279131_pcie *zp = to_zx279131_pcie(pci);

	zx279131_enable_cci(zp);

	if (zp->port_id == 0) {
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_CLK_CTRL, 0, 0x700);
		writel(0x22, zp->sysctrl + ZX_SYSCTRL_P0_COHERENT);

		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P0_CTRL1, 0, 0xb5);
		mdelay(2);
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_RST_CTRL, 0, 0x1000);
		mdelay(2);
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_RST_CTRL, 0, 0x6000);
		mdelay(2);
		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P0_CTRL1, 0x100, 0);
		mdelay(2);
		zx279131_rmw(zp->pinmux + ZX_PINMUX_PCIE, 0x01, 0);
		mdelay(2);
		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P0_CTRL0, 0x01, 0);
		mdelay(2);
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_MISC_CTRL, BIT(26), 0);
		mdelay(2);
		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P0_CTRL0, 0, 0x01);
		mdelay(2);
	} else {
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_CLK_CTRL, 0, 0xe0);
		writel(0x22, zp->sysctrl + ZX_SYSCTRL_P1_COHERENT);

		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P1_CTRL1, 0, 0xb5);
		mdelay(2);
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_RST_CTRL, 0, 0x80);
		mdelay(2);
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_RST_CTRL, 0, 0x300);
		mdelay(2);
		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P1_CTRL1, 0x100, 0);
		mdelay(2);
		zx279131_rmw(zp->pinmux + ZX_PINMUX_PCIE, 0x10, 0);
		mdelay(2);
		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P1_CTRL0, 0x01, 0);
		mdelay(2);
		zx279131_rmw(zp->topcrm + ZX_TOPCRM_MISC_CTRL, BIT(26), 0);
		mdelay(2);
		zx279131_rmw(zp->sysctrl + ZX_SYSCTRL_P1_CTRL0, 0, 0x01);
		mdelay(2);
	}

	return 0;
}

static int zx279131_pcie_no_msi(struct dw_pcie_rp *pp)
{
	return 0;
}

static const struct dw_pcie_ops zx279131_dw_pcie_ops = {
	.start_link = zx279131_pcie_start_link,
	.link_up = zx279131_pcie_link_up,
};

static const struct dw_pcie_host_ops zx279131_pcie_host_ops = {
	.init = zx279131_pcie_host_init,
	.msi_init = zx279131_pcie_no_msi,
};

static int zx279131_pcie_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct zx279131_pcie *zp;
	u32 port_id;
	int ret;

	ret = of_property_read_u32(dev->of_node, "zte,port-id", &port_id);
	if (ret || port_id > 1) {
		dev_err(dev, "Invalid or missing zte,port-id\n");
		return -EINVAL;
	}

	zp = devm_kzalloc(dev, sizeof(*zp), GFP_KERNEL);
	if (!zp)
		return -ENOMEM;

	zp->port_id = port_id;
	zp->phy = devm_platform_ioremap_resource_byname(pdev, "phy");
	if (IS_ERR(zp->phy))
		return PTR_ERR(zp->phy);

	zp->sysctrl = devm_ioremap(dev, ZX_SYSCTRL_BASE, ZX_SYSCTRL_SIZE);
	zp->topcrm = devm_ioremap(dev, ZX_TOPCRM_BASE, ZX_TOPCRM_SIZE);
	zp->pinmux = devm_ioremap(dev, ZX_PINMUX_BASE, ZX_PINMUX_SIZE);
	zp->cci = devm_ioremap(dev, ZX_CCI_BASE, ZX_CCI_SIZE);
	if (!zp->sysctrl || !zp->topcrm || !zp->pinmux || !zp->cci)
		return -ENOMEM;

	zp->pci.dev = dev;
	zp->pci.ops = &zx279131_dw_pcie_ops;
	zp->pci.pp.ops = &zx279131_pcie_host_ops;

	platform_set_drvdata(pdev, zp);

	ret = dw_pcie_host_init(&zp->pci.pp);
	if (ret) {
		dev_err(dev, "PCIe%u host init failed: %d\n", port_id, ret);
		return ret;
	}

	dev_info(dev, "PCIe%u link %s (LNKSTA=0x%08x sysctrl=0x%x phy0=0x%x phy30=0x%x cci=0x%x)\n",
		 port_id,
		 zx279131_pcie_link_up(&zp->pci) ? "up" : "down",
		 dw_pcie_readl_dbi(&zp->pci, 0x80),
		 readl(zp->sysctrl + (port_id ? ZX_SYSCTRL_P1_CTRL0 : ZX_SYSCTRL_P0_CTRL0)),
		 readl(zp->phy + ZX_PHY_CTRL0),
		 readl(zp->phy + 0x30),
		 readl(zp->cci + ZX_CCI_S3_SNOOP));

	return 0;
}

static const struct of_device_id zx279131_pcie_of_match[] = {
	{ .compatible = "zte,zx279131-pcie" },
	{ }
};

static struct platform_driver zx279131_pcie_driver = {
	.driver = {
		.name = "zx279131-pcie",
		.of_match_table = zx279131_pcie_of_match,
		.suppress_bind_attrs = true,
	},
	.probe = zx279131_pcie_probe,
};
builtin_platform_driver(zx279131_pcie_driver);
