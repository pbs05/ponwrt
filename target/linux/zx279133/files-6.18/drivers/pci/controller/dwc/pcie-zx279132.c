// SPDX-License-Identifier: GPL-2.0
/*
 * PCIe host controller driver for ZTE ZX279132 SoC
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/pci.h>
#include <linux/platform_device.h>
#include <linux/types.h>

#include "pcie-designware.h"

#define ZX_SYSCTRL_BASE		0x10e00000
#define ZX_SYSCTRL_SIZE		0x1000
#define ZX_TOPCRM_BASE		0x10e10000
#define ZX_TOPCRM_SIZE		0x1000
#define ZX_PHY_BASE		0x15206000
#define ZX133_PHY_BASE		0x15204000
#define ZX133_CSR0_BASE		0x15201000
#define ZX133_CSR1_BASE		0x15203000
#define ZX133_SPIMODE_BASE	0x00600060
#define ZX_PHY_SIZE		0x1000

#define ZX_SYSCTRL_P0_CTRL0	0x0040
#define ZX_SYSCTRL_P1_CTRL0	0x0048
#define ZX_SYSCTRL_P2_CTRL0	0x004c
#define ZX_SYSCTRL_P0_COHERENT	0x0050
#define ZX_SYSCTRL_P1_COHERENT	0x0054
#define ZX_SYSCTRL_CCI_OVERRIDE0 0x0078
#define ZX_SYSCTRL_CCI_OVERRIDE1 0x007c

#define ZX_TOPCRM_CLK_GATE3	0x003c
#define ZX_TOPCRM_RST_CTRL	0x0060

#define ZX_CSR_APP_CTRL		0x0008
#define ZX_CSR_APP_LTSSM_EN	BIT(11)
#define ZX_CSR_INTA_EN		0x0060
#define ZX_CSR_INTB_EN		0x006c
#define ZX_CSR_INTC_EN		0x0078
#define ZX_CSR_INTD_EN		0x0084
#define ZX_CSR_INTX_GLOBAL_EN	0x008c
#define ZX_CSR_LTSSM_STAT0	0x00a4
#define ZX_CSR_LTSSM_STAT1	0x0108
#define ZX_LTSSM_MASK		0x3fU
#define ZX_LTSSM_L0		0x11U

#define ZX_PHY_CTRL0		0x0000
#define ZX_PHY_LOCK_STAT	0x003c

struct zx279132_phy_reg {
	u16 offset;
	u32 val;
};

static const struct zx279132_phy_reg zx279132_phy_regs[] = {
	/* Macro 0 */
	{ 0x02c, 0x01440000 },
	{ 0x030, 0x10000300 },
	{ 0x050, 0x00008ac0 },
	{ 0x060, 0x0000180f },
	{ 0x064, 0x02070004 },
	{ 0x068, 0x30000000 },
	{ 0x06c, 0x33315200 },
	{ 0x070, 0x203c003e },
	{ 0x074, 0x00000003 },
	{ 0x078, 0x000a0202 },
	{ 0x07c, 0x000000e0 },
	{ 0x084, 0x032480c1 },
	{ 0x088, 0x022a40c1 },
	{ 0x090, 0x111c8684 },
	{ 0x094, 0x20010044 },
	{ 0x0a4, 0x02060e0e },
	{ 0x0ac, 0x03a88812 },
	{ 0x0cc, 0x00500000 },
	/* Macro 1 (2x1 bifurcated) */
	{ 0x0fc, 0x01444400 },
	{ 0x100, 0x10000300 },
	{ 0x114, 0x002000e0 },
	{ 0x124, 0x008ae000 },
	{ 0x128, 0x0000008a },
	{ 0x144, 0x0000180f },
	{ 0x148, 0x0000180f },
	{ 0x14c, 0x02070004 },
	{ 0x150, 0x30000000 },
	{ 0x154, 0x33315200 },
	{ 0x158, 0x203c003e },
	{ 0x15c, 0x00000003 },
	{ 0x160, 0x000a0202 },
	{ 0x164, 0x02070004 },
	{ 0x168, 0x30000000 },
	{ 0x16c, 0x33315200 },
	{ 0x170, 0x203c003e },
	{ 0x174, 0x00000003 },
	{ 0x178, 0x000a0202 },
	{ 0x17c, 0x000000e0 },
	{ 0x184, 0x032480c1 },
	{ 0x188, 0x022a40c1 },
	{ 0x190, 0x111c8684 },
	{ 0x194, 0x20010044 },
	{ 0x1a4, 0x02060e0e },
	{ 0x1ac, 0x03a88812 },
	{ 0x1bc, 0x02060e0e },
	{ 0x1c4, 0x03a88812 },
};

struct zx279132_pcie {
	struct dw_pcie pci;
	void __iomem *csr;
	void __iomem *phy;
	void __iomem *sysctrl;
	void __iomem *topcrm;
	void __iomem *spimode;
	struct clk_bulk_data *clks;
	int num_clks;
	struct gpio_desc *ep_reset;
	struct gpio_desc *pwr_3v3;
	struct gpio_desc *pwr_1v8;
	struct gpio_desc *pwr_1v0;
	u32 port_id;
	bool is_zx279133;
};

#define to_zx279132_pcie(x) container_of((x), struct zx279132_pcie, pci)

static const struct zx279132_phy_reg zx279133_phy_regs[] = {
	{ 0x174, 0x00752752 },
	{ 0x338, 0x00752752 },
	{ 0x17c, 0x00643643 },
	{ 0x340, 0x00643643 },
	{ 0x11c, 0x60000d10 },
	{ 0x0a4, 0x183e0000 },
	{ 0x0b4, 0x0000d009 },
	{ 0x15c, 0x07d55000 },
	{ 0x160, 0x030e3f00 },
	{ 0x168, 0x102a5880 },
	{ 0x16c, 0x0000000b },
	{ 0x180, 0x01970377 },
	{ 0x184, 0x00190287 },
	{ 0x188, 0x00190028 },
	{ 0x2e0, 0x60000d10 },
	{ 0x2e4, 0x08330100 },
	{ 0x264, 0x183e0000 },
	{ 0x274, 0x0000d009 },
	{ 0x320, 0x07d55000 },
	{ 0x324, 0x030e3f00 },
	{ 0x32c, 0x102a5880 },
	{ 0x330, 0x0000000b },
	{ 0x344, 0x01970377 },
	{ 0x348, 0x00190287 },
	{ 0x34c, 0x00190028 },
	{ 0x124, 0x00c21407 },
	{ 0x11c, 0x60000d00 },
	{ 0x128, 0x017c0010 },
	{ 0x2e8, 0x00c21407 },
	{ 0x2e0, 0x60000d00 },
	{ 0x2ec, 0x017c0010 },
};

static DEFINE_MUTEX(zx279132_pcie_lock);
static bool zx279132_common_ready;

static void zx279132_pcie_power_on(struct zx279132_pcie *zp)
{
	if (zp->ep_reset)
		gpiod_set_value_cansleep(zp->ep_reset, 1);

	if (zp->pwr_1v0)
		gpiod_direction_output(zp->pwr_1v0, 0);
	if (zp->pwr_1v8)
		gpiod_direction_output(zp->pwr_1v8, 0);
	if (zp->pwr_3v3) {
		gpiod_direction_output(zp->pwr_3v3, 0);
		msleep(20);
		gpiod_set_value_cansleep(zp->pwr_3v3, 1);
		msleep(10);
	} else if (zp->pwr_1v8 || zp->pwr_1v0) {
		msleep(10);
	}
	if (zp->pwr_1v8) {
		gpiod_set_value_cansleep(zp->pwr_1v8, 1);
		msleep(7);
	}
	if (zp->pwr_1v0) {
		gpiod_set_value_cansleep(zp->pwr_1v0, 1);
		msleep(10);
	}
}

static void zx279133_pcie_common_init(struct zx279132_pcie *zp)
{
	struct device *dev = zp->pci.dev;
	void __iomem *csr0, *csr1;
	u32 val;
	int i;

	mutex_lock(&zx279132_pcie_lock);
	if (zx279132_common_ready)
		goto out_unlock;

	val = readl(zp->topcrm + ZX_TOPCRM_CLK_GATE3);
	writel(val | BIT(0) | BIT(1), zp->topcrm + ZX_TOPCRM_CLK_GATE3);

	zx279132_pcie_power_on(zp);

	writel(readl(zp->sysctrl + ZX_SYSCTRL_P0_CTRL0) & ~BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P0_CTRL0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_P1_CTRL0) & ~BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P1_CTRL0);

	writel(0xaa, zp->sysctrl + ZX_SYSCTRL_P0_COHERENT);
	writel(0xaa, zp->sysctrl + ZX_SYSCTRL_P1_COHERENT);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE0) | 0x00200020U,
	       zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE1) | 0x00200020U,
	       zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE1);

	val = readl(zp->topcrm + ZX_TOPCRM_RST_CTRL);
	writel(val & ~BIT(6), zp->topcrm + ZX_TOPCRM_RST_CTRL);
	msleep(10);
	writel(val | BIT(6), zp->topcrm + ZX_TOPCRM_RST_CTRL);
	msleep(10);

	writel(readl(zp->phy + ZX_PHY_CTRL0) & ~0x0f0fU, zp->phy + ZX_PHY_CTRL0);
	for (i = 0; i < ARRAY_SIZE(zx279133_phy_regs); i++)
		writel(zx279133_phy_regs[i].val,
		       zp->phy + zx279133_phy_regs[i].offset);

	writel(readl(zp->phy + ZX_PHY_CTRL0) | 0x0808U, zp->phy + ZX_PHY_CTRL0);
	usleep_range(1000, 2000);
	writel(readl(zp->phy + ZX_PHY_CTRL0) | 0x0707U, zp->phy + ZX_PHY_CTRL0);
	msleep(10);

	csr0 = ioremap(ZX133_CSR0_BASE, 0x1000);
	csr1 = ioremap(ZX133_CSR1_BASE, 0x1000);
	if (csr0 && csr1) {
		for (i = 0; i < 50; i++) {
			if (!((readl(csr0 + 0x0cc) | readl(csr1 + 0x0cc)) & BIT(14)))
				break;
			msleep(1);
		}
		if (i == 50)
			dev_warn(dev, "PCIe133 PHY ready timeout (c0=0x%08x c1=0x%08x)\n",
				 readl(csr0 + 0x0cc), readl(csr1 + 0x0cc));
	}
	if (csr0)
		iounmap(csr0);
	if (csr1)
		iounmap(csr1);

	writel(readl(zp->sysctrl + ZX_SYSCTRL_P0_CTRL0) | BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P0_CTRL0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_P1_CTRL0) | BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P1_CTRL0);

	if (zp->ep_reset) {
		msleep(200);
		gpiod_set_value_cansleep(zp->ep_reset, 0);
		msleep(100);
	}

	dev_info(dev, "ZX279133 PCIe PHY ready: phy0=0x%08x\n",
		 readl(zp->phy + ZX_PHY_CTRL0));

	WRITE_ONCE(zx279132_common_ready, true);
out_unlock:
	mutex_unlock(&zx279132_pcie_lock);
}

/* Sequence shared SoC coherency, power rails, resets, and PCIe PHY once. */
static void zx279132_pcie_common_init(struct zx279132_pcie *zp)
{
	struct device *dev = zp->pci.dev;
	u32 val;
	int i;

	mutex_lock(&zx279132_pcie_lock);
	if (zx279132_common_ready)
		goto out_unlock;

	val = readl(zp->topcrm + ZX_TOPCRM_CLK_GATE3);
	writel(val | BIT(0) | BIT(1), zp->topcrm + ZX_TOPCRM_CLK_GATE3);

	/*
	 * Assert PERST# before cycling rails and keep it low across all
	 * host PCIe PHY/controller resets so MT7916 never samples an unstable
	 * REFCLK or sees U-Boot's partial 1.8V rail without 3.3V/1.0V.
	 */
	if (zp->ep_reset)
		gpiod_set_value_cansleep(zp->ep_reset, 1);
	(void)zx279132_pcie_power_on;
	if (zp->pwr_1v0)
		gpiod_direction_output(zp->pwr_1v0, 0);
	if (zp->pwr_1v8)
		gpiod_direction_output(zp->pwr_1v8, 0);
	if (zp->pwr_3v3) {
		gpiod_direction_output(zp->pwr_3v3, 0);
		msleep(20);
		gpiod_set_value_cansleep(zp->pwr_3v3, 1);
		msleep(10);
	} else if (zp->pwr_1v8 || zp->pwr_1v0) {
		msleep(10);
	}
	if (zp->pwr_1v8) {
		gpiod_set_value_cansleep(zp->pwr_1v8, 1);
		msleep(7);
	}
	if (zp->pwr_1v0) {
		gpiod_set_value_cansleep(zp->pwr_1v0, 1);
		msleep(10);
	}

	writel(0xaa, zp->sysctrl + ZX_SYSCTRL_P0_COHERENT);
	writel(0xaa, zp->sysctrl + ZX_SYSCTRL_P1_COHERENT);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE0) | 0x00200020U,
	       zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE1) | 0x00200020U,
	       zp->sysctrl + ZX_SYSCTRL_CCI_OVERRIDE1);

	val = readl(zp->topcrm + ZX_TOPCRM_RST_CTRL);
	writel(val & ~BIT(6), zp->topcrm + ZX_TOPCRM_RST_CTRL);
	mdelay(10);
	writel(val | BIT(6), zp->topcrm + ZX_TOPCRM_RST_CTRL);
	mdelay(10);

	writel(readl(zp->sysctrl + ZX_SYSCTRL_P0_CTRL0) & ~BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P0_CTRL0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_P1_CTRL0) & ~BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P1_CTRL0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_P2_CTRL0) & ~BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P2_CTRL0);
	mdelay(10);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_P0_CTRL0) | BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P0_CTRL0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_P1_CTRL0) | BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P1_CTRL0);
	writel(readl(zp->sysctrl + ZX_SYSCTRL_P2_CTRL0) | BIT(0),
	       zp->sysctrl + ZX_SYSCTRL_P2_CTRL0);
	mdelay(10);

	writel(readl(zp->phy + ZX_PHY_CTRL0) & 0xc007ffffU,
	       zp->phy + ZX_PHY_CTRL0);
	mdelay(1);

	for (i = 0; i < ARRAY_SIZE(zx279132_phy_regs); i++)
		writel(zx279132_phy_regs[i].val,
		       zp->phy + zx279132_phy_regs[i].offset);

	val = readl(zp->phy + ZX_PHY_CTRL0);
	val |= 0x40000000U;
	writel(val, zp->phy + ZX_PHY_CTRL0);
	mdelay(1);
	val |= 0x30000000U;
	writel(val, zp->phy + ZX_PHY_CTRL0);
	mdelay(2);
	val |= 0x0ff80000U;
	writel(val, zp->phy + ZX_PHY_CTRL0);
	mdelay(10);

	for (i = 0; i < 50; i++) {
		if (readl(zp->phy + 0x01dc) & BIT(6))
			break;
		mdelay(1);
	}
	if (i == 50)
		dev_warn(dev, "PCIe PHY ready timeout (phy1dc=0x%08x)\n",
			 readl(zp->phy + 0x01dc));

	if (zp->ep_reset) {
		msleep(460);
		gpiod_set_value_cansleep(zp->ep_reset, 0);
		msleep(100);
	}

	dev_info(dev, "PCIe PHY ready: phy0=0x%08x phy3c=0x%08x phy1dc=0x%08x\n",
		 readl(zp->phy + ZX_PHY_CTRL0),
		 readl(zp->phy + ZX_PHY_LOCK_STAT),
		 readl(zp->phy + 0x01dc));

	zx279132_common_ready = true;
out_unlock:
	mutex_unlock(&zx279132_pcie_lock);
}

static bool zx279132_pcie_link_up(struct dw_pcie *pci)
{
	struct zx279132_pcie *zp = to_zx279132_pcie(pci);

	if (zp->is_zx279133)
		return !!(readl(zp->csr + 0x0100) & BIT(0));

	return ((readl(zp->csr + ZX_CSR_LTSSM_STAT1) & ZX_LTSSM_MASK) ==
		ZX_LTSSM_L0) ||
	       ((readl(zp->csr + ZX_CSR_LTSSM_STAT0) & ZX_LTSSM_MASK) ==
		ZX_LTSSM_L0);
}

static int zx279132_pcie_start_link(struct dw_pcie *pci)
{
	struct zx279132_pcie *zp = to_zx279132_pcie(pci);
	u32 val;
	int i;

	val = readl(zp->csr + ZX_CSR_APP_CTRL);
	writel(val & ~ZX_CSR_APP_LTSSM_EN, zp->csr + ZX_CSR_APP_CTRL);

	if (pci->max_link_speed >= 1) {
		u32 lctl2 = dw_pcie_readl_dbi(pci, 0xa0);

		dw_pcie_writel_dbi(pci, 0xa0,
				   (lctl2 & ~(0xfU | BIT(4))) | pci->max_link_speed);
		if (pci->max_link_speed == 2) {
			u32 lwsc = dw_pcie_readl_dbi(pci, 0x80c);

			dw_pcie_writel_dbi(pci, 0x80c, lwsc | BIT(17));
		}
	}

	if (zp->is_zx279133) {
		dw_pcie_writel_dbi(pci, 0x708, 0x00400004U);
		dw_pcie_writel_dbi(pci, 0x8a8,
				   (dw_pcie_readl_dbi(pci, 0x8a8) & 0xff0000ffU) |
				   0x2200U);
		dw_pcie_writel_dbi(pci, 0x890,
				   dw_pcie_readl_dbi(pci, 0x890) & ~BIT(16));
		msleep(10);
		dw_pcie_writel_dbi(pci, 0x154, 0xff52ff52U);
		for (i = 0; i < 100; i++)
			dw_pcie_writel_dbi(pci, 0x8c4,
					   dw_pcie_readl_dbi(pci, 0x8c4) & ~0xffU);
		dw_pcie_writel_dbi(pci, 0x8bc,
				   dw_pcie_readl_dbi(pci, 0x8bc) & ~BIT(0));
		if (zp->spimode) {
			u32 off = zp->port_id ? 0x0cU : 0x00U;
			u32 bits = zp->port_id ? 0x03000000U : 0x000c0000U;

			writel(readl(zp->spimode + off) | bits,
			       zp->spimode + off);
		}
	}

	val = readl(zp->csr + ZX_CSR_APP_CTRL);
	writel(val | ZX_CSR_APP_LTSSM_EN, zp->csr + ZX_CSR_APP_CTRL);

	return 0;
}

static int zx279132_pcie_host_init(struct dw_pcie_rp *pp)
{
	struct dw_pcie *pci = to_dw_pcie_from_pp(pp);
	struct zx279132_pcie *zp = to_zx279132_pcie(pci);

	if (zp->is_zx279133) {
		zx279133_pcie_common_init(zp);

		/* Enable Legacy INTx (INTA..INTD) forwarding in ZX279133 CSR */
		writel(1, zp->csr + 0x0050);
		writel(1, zp->csr + 0x005c);
		writel(1, zp->csr + 0x0068);
		writel(1, zp->csr + 0x0074);
		writel(1, zp->csr + 0x0080);
		writel(1, zp->csr + 0x0088);
		return 0;
	}

	zx279132_pcie_common_init(zp);

	/* Enable Legacy INTx (INTA..INTD) forwarding in CSR */
	writel(1, zp->csr + ZX_CSR_INTA_EN);
	writel(1, zp->csr + ZX_CSR_INTB_EN);
	writel(1, zp->csr + ZX_CSR_INTC_EN);
	writel(1, zp->csr + ZX_CSR_INTD_EN);
	writel(1, zp->csr + ZX_CSR_INTX_GLOBAL_EN);

	return 0;
}

static int zx279132_pcie_no_msi(struct dw_pcie_rp *pp)
{
	return 0;
}

static const struct dw_pcie_ops zx279132_dw_pcie_ops = {
	.start_link = zx279132_pcie_start_link,
	.link_up = zx279132_pcie_link_up,
};

static const struct dw_pcie_host_ops zx279132_pcie_host_ops = {
	.init = zx279132_pcie_host_init,
	.msi_init = zx279132_pcie_no_msi,
};

static int zx279132_pcie_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct zx279132_pcie *zp;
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
	zp->is_zx279133 = of_device_is_compatible(dev->of_node, "zte,zx279133-pcie");
	zp->pci.dev = dev;
	zp->pci.ops = &zx279132_dw_pcie_ops;
	zp->pci.pp.ops = &zx279132_pcie_host_ops;

	zp->csr = devm_platform_ioremap_resource_byname(pdev, "csr");
	if (IS_ERR(zp->csr))
		return PTR_ERR(zp->csr);

	/* Map shared SoC control blocks without requesting exclusive regions */
	zp->phy = devm_ioremap(dev,
			       zp->is_zx279133 ? ZX133_PHY_BASE : ZX_PHY_BASE,
			       ZX_PHY_SIZE);
	zp->sysctrl = devm_ioremap(dev, ZX_SYSCTRL_BASE, ZX_SYSCTRL_SIZE);
	zp->topcrm = devm_ioremap(dev, ZX_TOPCRM_BASE, ZX_TOPCRM_SIZE);
	if (zp->is_zx279133)
		zp->spimode = devm_ioremap(dev, ZX133_SPIMODE_BASE, 0x20);
	if (!zp->phy || !zp->sysctrl || !zp->topcrm)
		return -ENOMEM;

	ret = devm_clk_bulk_get_all_enabled(dev, &zp->clks);
	if (ret < 0)
		return dev_err_probe(dev, ret, "Failed to get/enable clocks\n");
	zp->num_clks = ret;

	zp->ep_reset = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(zp->ep_reset))
		return dev_err_probe(dev, PTR_ERR(zp->ep_reset),
				     "Failed to get reset GPIO\n");

	zp->pwr_3v3 = devm_gpiod_get_optional(dev, "wifi-3v3", GPIOD_ASIS);
	if (IS_ERR(zp->pwr_3v3))
		return dev_err_probe(dev, PTR_ERR(zp->pwr_3v3),
				     "Failed to get wifi-3v3 GPIO\n");

	zp->pwr_1v8 = devm_gpiod_get_optional(dev, "wifi-1v8", GPIOD_ASIS);
	if (IS_ERR(zp->pwr_1v8))
		return dev_err_probe(dev, PTR_ERR(zp->pwr_1v8),
				     "Failed to get wifi-1v8 GPIO\n");

	zp->pwr_1v0 = devm_gpiod_get_optional(dev, "wifi-1v0", GPIOD_ASIS);
	if (IS_ERR(zp->pwr_1v0))
		return dev_err_probe(dev, PTR_ERR(zp->pwr_1v0),
				     "Failed to get wifi-1v0 GPIO\n");

	if (port_id > 0 && !zp->ep_reset && !READ_ONCE(zx279132_common_ready))
		return -EPROBE_DEFER;

	platform_set_drvdata(pdev, zp);

	ret = dw_pcie_host_init(&zp->pci.pp);
	if (ret) {
		dev_err(dev, "PCIe%u host init failed: %d\n", port_id, ret);
		return ret;
	}

	dev_info(dev,
		 "PCIe%u link %s (LNKSTA=0x%08x csr08=0x%08x csra4=0x%08x csr108=0x%08x)\n",
		 port_id,
		 zx279132_pcie_link_up(&zp->pci) ? "up" : "down",
		 dw_pcie_readl_dbi(&zp->pci, 0x80),
		 readl(zp->csr + ZX_CSR_APP_CTRL),
		 readl(zp->csr + ZX_CSR_LTSSM_STAT0),
		 readl(zp->csr + ZX_CSR_LTSSM_STAT1));

	return 0;
}

static const struct of_device_id zx279132_pcie_of_match[] = {
	{ .compatible = "zte,zx279132-pcie" },
	{ .compatible = "zte,zx279133-pcie" },
	{ }
};

static struct platform_driver zx279132_pcie_driver = {
	.driver = {
		.name = "zx279132-pcie",
		.of_match_table = zx279132_pcie_of_match,
		.suppress_bind_attrs = true,
	},
	.probe = zx279132_pcie_probe,
};
builtin_platform_driver(zx279132_pcie_driver);
