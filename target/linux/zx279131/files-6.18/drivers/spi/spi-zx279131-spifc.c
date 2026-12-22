// SPDX-License-Identifier: GPL-2.0-only
/*
 * SPI-NAND / SPI-MEM Flash Controller (SPIFC) driver for ZTE ZX279131
 */

#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/spi/spi.h>
#include <linux/spi/spi-mem.h>
#include <linux/unaligned.h>

#define SPIFC_START		0x04
#define SPIFC_ENABLE		0x08
#define SPIFC_FIFO_CTRL		0x0c
#define SPIFC_CMD_CFG		0x10
#define SPIFC_CMD_ATTR		0x14
#define SPIFC_XFER_LEN		0x18
#define SPIFC_ADDR		0x1c
#define SPIFC_OPCODE		0x20
#define SPIFC_INT_RAW		0x2c
#define SPIFC_INT_CLR		0x30
#define SPIFC_FIFO_STAT		0x34
#define SPIFC_FIFO_DATA		0x38

#define SPIFC_START_GO		BIT(0)
#define SPIFC_EN_BIT		BIT(0)
#define SPIFC_EN_STAT		BIT(1)
#define SPIFC_FIFO_CLR		0x1c440

#define SPIFC_CFG_TX_EN		BIT(0)
#define SPIFC_CFG_RX_EN		BIT(1)
#define SPIFC_CFG_DUMMY_EN	BIT(2)
#define SPIFC_CFG_ADDR_EN	BIT(4)

#define SPIFC_ATTR_MODE_MASK	(BIT(0) | BIT(2))
#define SPIFC_ATTR_MODE_SINGLE	0x0
#define SPIFC_ATTR_MODE_DUAL	0x4
#define SPIFC_ATTR_MODE_QUAD	0x5
#define SPIFC_ATTR_ALEN_SHIFT	5
#define SPIFC_ATTR_DUMMY_SHIFT	12

#define SPIFC_INT_CMD_END	BIT(0)
#define SPIFC_INT_ERR		BIT(1)
#define SPIFC_INT_CLR_ALL	0x3f

#define SPIFC_RX_CNT_MASK	GENMASK(12, 8)
#define SPIFC_TX_FREE_MASK	GENMASK(20, 16)

struct zx_spifc {
	void __iomem *base;
	struct device *dev;
	struct clk *wclk;
	struct clk *pclk;
};

static bool zx_spifc_supports_op(struct spi_mem *mem,
				 const struct spi_mem_op *op)
{
	if (!spi_mem_default_supports_op(mem, op))
		return false;

	if (op->cmd.nbytes != 1 || op->cmd.buswidth != 1)
		return false;

	if (op->addr.nbytes > 4)
		return false;
	if (op->addr.nbytes && op->addr.buswidth != 1)
		return false;

	if (op->dummy.nbytes > 8)
		return false;
	if (op->dummy.nbytes && op->dummy.buswidth != 1)
		return false;

	if (op->data.nbytes && op->data.buswidth != 1 &&
	    op->data.buswidth != 2 && op->data.buswidth != 4)
		return false;

	return true;
}

static int zx_spifc_read_fifo(struct zx_spifc *spifc, u8 *buf, size_t len)
{
	u32 stat, word;
	size_t words = len >> 2;
	size_t rem = len & 3;
	size_t i = 0;
	int ret;

	while (i < words) {
		ret = readl_poll_timeout(spifc->base + SPIFC_FIFO_STAT, stat,
					 stat & SPIFC_RX_CNT_MASK, 0, 200000);
		if (ret)
			return ret;
		word = readl(spifc->base + SPIFC_FIFO_DATA);
		put_unaligned_le32(word, buf + (i << 2));
		i++;
	}

	if (rem) {
		ret = readl_poll_timeout(spifc->base + SPIFC_FIFO_STAT, stat,
					 stat & SPIFC_RX_CNT_MASK, 0, 200000);
		if (ret)
			return ret;
		word = readl(spifc->base + SPIFC_FIFO_DATA);
		memcpy(buf + (words << 2), &word, rem);
	}

	return 0;
}

static int zx_spifc_write_fifo(struct zx_spifc *spifc, const u8 *buf, size_t len)
{
	u32 stat, word;
	size_t words = len >> 2;
	size_t rem = len & 3;
	size_t i = 0;
	int ret;

	while (i < words) {
		ret = readl_poll_timeout(spifc->base + SPIFC_FIFO_STAT, stat,
					 stat & SPIFC_TX_FREE_MASK, 0, 200000);
		if (ret)
			return ret;
		word = get_unaligned_le32(buf + (i << 2));
		writel(word, spifc->base + SPIFC_FIFO_DATA);
		i++;
	}

	if (rem) {
		ret = readl_poll_timeout(spifc->base + SPIFC_FIFO_STAT, stat,
					 stat & SPIFC_TX_FREE_MASK, 0, 200000);
		if (ret)
			return ret;
		word = 0xffffffff;
		memcpy(&word, buf + (words << 2), rem);
		writel(word, spifc->base + SPIFC_FIFO_DATA);
	}

	return 0;
}

static int zx_spifc_exec_op(struct spi_mem *mem, const struct spi_mem_op *op)
{
	struct zx_spifc *spifc = spi_controller_get_devdata(mem->spi->controller);
	u32 cfg = 0, attr = 0, stat;
	int ret;

	if (!(readl(spifc->base + SPIFC_ENABLE) & SPIFC_EN_STAT))
		writel(readl(spifc->base + SPIFC_ENABLE) | SPIFC_EN_BIT,
		       spifc->base + SPIFC_ENABLE);

	if (op->addr.nbytes) {
		cfg |= SPIFC_CFG_ADDR_EN;
		attr |= ((op->addr.nbytes - 1) & 0x3) << SPIFC_ATTR_ALEN_SHIFT;
	}
	if (op->dummy.nbytes) {
		cfg |= SPIFC_CFG_DUMMY_EN;
		attr |= (op->dummy.nbytes & 0x3f) << SPIFC_ATTR_DUMMY_SHIFT;
	}
	if (op->data.nbytes) {
		if (op->data.dir == SPI_MEM_DATA_IN)
			cfg |= SPIFC_CFG_RX_EN;
		else
			cfg |= SPIFC_CFG_TX_EN;

		if (op->data.buswidth == 2)
			attr |= SPIFC_ATTR_MODE_DUAL;
		else if (op->data.buswidth == 4)
			attr |= SPIFC_ATTR_MODE_QUAD;
	}

	writel(attr, spifc->base + SPIFC_CMD_ATTR);
	writel(op->data.nbytes ? op->data.nbytes - 1 : 0,
	       spifc->base + SPIFC_XFER_LEN);
	writel((u32)op->addr.val, spifc->base + SPIFC_ADDR);
	writel(op->cmd.opcode, spifc->base + SPIFC_OPCODE);
	writel(cfg, spifc->base + SPIFC_CMD_CFG);

	writel(readl(spifc->base + SPIFC_FIFO_CTRL) | SPIFC_FIFO_CLR,
	       spifc->base + SPIFC_FIFO_CTRL);
	writel(SPIFC_INT_CLR_ALL, spifc->base + SPIFC_INT_CLR);

	writel(readl(spifc->base + SPIFC_START) | SPIFC_START_GO,
	       spifc->base + SPIFC_START);

	if (op->data.nbytes) {
		if (op->data.dir == SPI_MEM_DATA_IN)
			ret = zx_spifc_read_fifo(spifc, op->data.buf.in,
						 op->data.nbytes);
		else
			ret = zx_spifc_write_fifo(spifc, op->data.buf.out,
						  op->data.nbytes);
		if (ret) {
			dev_err(spifc->dev, "FIFO timeout op=0x%02x len=%u\n",
				op->cmd.opcode, op->data.nbytes);
			return ret;
		}
	}

	ret = readl_poll_timeout(spifc->base + SPIFC_INT_RAW, stat,
				 stat & SPIFC_INT_CMD_END, 0, 500000);
	if (ret) {
		dev_err(spifc->dev, "CMD timeout op=0x%02x stat=0x%08x\n",
			op->cmd.opcode, stat);
		return ret;
	}

	if (stat & SPIFC_INT_ERR)
		dev_warn(spifc->dev, "spifc error flag op=0x%02x stat=0x%08x\n",
			 op->cmd.opcode, stat);

	return 0;
}

static const struct spi_controller_mem_ops zx_spifc_mem_ops = {
	.supports_op = zx_spifc_supports_op,
	.exec_op = zx_spifc_exec_op,
};

static int zx_spifc_probe(struct platform_device *pdev)
{
	struct spi_controller *ctlr;
	struct zx_spifc *spifc;
	int ret;

	ctlr = devm_spi_alloc_host(&pdev->dev, sizeof(*spifc));
	if (!ctlr)
		return -ENOMEM;

	spifc = spi_controller_get_devdata(ctlr);
	spifc->dev = &pdev->dev;
	spifc->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(spifc->base))
		return PTR_ERR(spifc->base);

	spifc->wclk = devm_clk_get_optional_enabled(&pdev->dev, "spi_wclk");
	if (IS_ERR(spifc->wclk))
		return dev_err_probe(&pdev->dev, PTR_ERR(spifc->wclk),
				     "failed to enable spi_wclk\n");

	spifc->pclk = devm_clk_get_optional_enabled(&pdev->dev, "spi_pclk");
	if (IS_ERR(spifc->pclk))
		return dev_err_probe(&pdev->dev, PTR_ERR(spifc->pclk),
				     "failed to enable spi_pclk\n");

	ctlr->dev.of_node = pdev->dev.of_node;
	ctlr->num_chipselect = 1;
	ctlr->mode_bits = SPI_RX_DUAL | SPI_RX_QUAD | SPI_TX_QUAD;
	ctlr->mem_ops = &zx_spifc_mem_ops;

	platform_set_drvdata(pdev, ctlr);

	ret = devm_spi_register_controller(&pdev->dev, ctlr);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "failed to register spi controller\n");

	dev_info(&pdev->dev, "ZTE ZX279131 SPIFC registered\n");
	return 0;
}

static const struct of_device_id zx_spifc_of_match[] = {
	{ .compatible = "zte,zx279131-spifc" },
	{ .compatible = "zte,ZX279131-spifc" },
	{ }
};
MODULE_DEVICE_TABLE(of, zx_spifc_of_match);

static struct platform_driver zx_spifc_driver = {
	.driver = {
		.name = "zx279131-spifc",
		.of_match_table = zx_spifc_of_match,
	},
	.probe = zx_spifc_probe,
};
module_platform_driver(zx_spifc_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("ZTE ZX279131 SPIFC controller driver");
