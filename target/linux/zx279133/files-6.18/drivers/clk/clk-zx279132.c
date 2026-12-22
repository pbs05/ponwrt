// SPDX-License-Identifier: GPL-2.0-only
/*
 * Clock driver for ZTE ZX279132 SoC (topcrm, lsp0crpm, lsp1crpm)
 */

#include <linux/clk-provider.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

static DEFINE_SPINLOCK(zx279132_clk_lock);

static const struct clk_div_table sys_div_table[] = {
	{ 0, 1 },
	{ 1, 2 },
	{ 2, 4 },
	{ 3, 6 },
	{ 0, 0 },
};

static const char * const sys_aclk_parents[] = {
	"osc25m", "clk200m", "clk250m", "clk308m"
};

static const char * const a53_mclk_parents[] = {
	"osc25m", "clk100m", "clk250m", "clk400m",
	"clk500m", "clk615m", "clk1000m", "clk1100m"
};

static const char * const cci_aclk_parents[] = {
	"osc25m", "clk308m", "clk500m", "clk615m"
};

static const char * const cci_aclk_133_parents[] = {
	"osc25m", "clk200m", "clk344m", "clk400m",
	"clk500m", "clk550m", "clk625m", "clk688m"
};

static const char * const spifc_wclk_parents[] = {
	"osc25m", "clk125m", "clk154m", "clk200m"
};

static const char * const spifc_wclk_133_parents[] = {
	"osc25m", "clk50m", "clk100m", "clk125m",
	"clk142m857", "clk156m25", "clk172m", "clk200m"
};

struct zx_fixed_rate_def {
	u8 idx;
	const char *name;
	const char *parent;
	unsigned long rate;
};

static const struct zx_fixed_rate_def top_fixed_rates[] __initconst = {
	{ 0x01, "osc50m",     NULL,     50000000 },
	{ 0x02, "clk2000m",   "osc25m", 2000000000UL },
	{ 0x03, "clk1000m",   "osc25m", 1000000000UL },
	{ 0x04, "clk500m",    "osc25m", 500000000 },
	{ 0x05, "clk250m",    "osc25m", 250000000 },
	{ 0x06, "clk125m",    "osc25m", 125000000 },
	{ 0x07, "clk62m5",    "osc25m", 62500000 },
	{ 0x08, "clk400m",    "osc25m", 400000000 },
	{ 0x09, "clk200m",    "osc25m", 200000000 },
	{ 0x0a, "clk100m",    "osc25m", 100000000 },
	{ 0x0b, "clk50m",     "osc25m", 50000000 },
	{ 0x0c, "clk1m",      "osc25m", 1000000 },
	{ 0x0d, "clk1229m",   "osc25m", 1229000000UL },
	{ 0x0e, "clk615m",    "osc25m", 614500000 },
	{ 0x0f, "clk308m",    "osc25m", 307250000 },
	{ 0x10, "clk154m",    "osc25m", 153625000 },
	{ 0x11, "clk49m152",  "osc25m", 49152000 },
	{ 0x12, "clk32k768",  "osc25m", 32768 },
	{ 0x13, "clk1100m",   "osc25m", 1100000000UL },
};

struct zx_gate_def {
	u8 idx;
	const char *name;
	const char *parent;
	u16 reg;
	u8 bit;
};

static const struct zx_gate_def top_gates[] __initconst = {
	/* top_clk_gate2 @ +0x38 */
	{ 0x20, "lsp0_100m",         "clk100m",        0x38, 12 },
	{ 0x21, "lsp0_25m",          "osc25m",         0x38, 13 },
	{ 0x22, "lsp0_32k",          "clk32k768",      0x38, 14 },
	{ 0x23, "lsp0_pclk",         "sys_pclk",       0x38, 15 },
	{ 0x24, "spifc_wclk",        "spifc_wclk_mux", 0x38, 16 },
	{ 0x25, "lsp1_100m",         "clk100m",        0x38, 20 },
	{ 0x26, "lsp1_25m",          "osc25m",         0x38, 21 },
	{ 0x27, "lsp1_32k",          "clk32k768",      0x38, 22 },
	{ 0x28, "lsp1_pclk",         "sys_pclk",       0x38, 23 },
	{ 0x29, "lsp1_aclk",         "sys_aclk",       0x38, 24 },
	{ 0x2a, "lsp1_49m152",       "clk49m152",      0x38, 25 },
	/* top_clk_gate3 @ +0x3c */
	{ 0x30, "pcie_pclk",         "sys_pclk",       0x3c, 0 },
	{ 0x31, "pcie_cci_aclk",     "cci_aclk",       0x3c, 1 },
	{ 0x32, "usb_pclk",          "sys_pclk",       0x3c, 4 },
	{ 0x33, "usb_cci_aclk",      "cci_aclk",       0x3c, 5 },
	{ 0x34, "usb_aclk",          "sys_aclk",       0x3c, 6 },
	/* top_clk_gate4 @ +0x40 */
	{ 0x36, "tempsensor_wclk",   "clk5m",          0x40, 0 },
	/* top_clk_gate5 @ +0x44 */
	{ 0x38, "pon_serdes_pclk",   "sys_pclk",       0x44, 0 },
	{ 0x39, "gephy_pclk",        "sys_pclk",       0x44, 4 },
	{ 0x3a, "uni_serdes_pclk",   "sys_pclk",       0x44, 8 },
	{ 0x3b, "uni_serdes_50m",    "clk50m",         0x44, 9 },
	/* top_clk_gate6 @ +0x48 */
	{ 0x40, "pon_idm_aclk",      "sys_aclk",       0x48, 0 },
	{ 0x41, "pon_tm_aclk",       "sys_aclk",       0x48, 1 },
	{ 0x42, "pon_pclk",          "sys_pclk",       0x48, 2 },
	{ 0x43, "pon_core_wclk",     "clk1000m",       0x48, 4 },
	{ 0x44, "pon_synce_clk",     "clk125m",        0x48, 6 },
	{ 0x45, "pon_smac_clk",      "clk125m",        0x48, 7 },
	{ 0x46, "pon_rgmii_clk",     "clk250m",        0x48, 8 },
	{ 0x47, "pon_woe0_wclk",     "clk500m",        0x48, 9 },
	{ 0x48, "pon_woe1_wclk",     "clk500m",        0x48, 10 },
	{ 0x49, "pon_1m_clk",        "clk1m",          0x48, 11 },
	{ 0x4a, "pon_mac_clk",       "clk250m",        0x48, 12 },
};

static struct clk_hw * __init zx_reg_fixed(const char *name, const char *parent,
					   unsigned long flags, unsigned long rate)
{
	return clk_hw_register_fixed_rate(NULL, name, parent, flags, rate);
}

static struct clk_hw * __init zx_reg_gate(const char *name, const char *parent,
					  void __iomem *reg, u8 bit)
{
	return clk_hw_register_gate(NULL, name, parent, CLK_IGNORE_UNUSED,
				    reg, bit, 0, &zx279132_clk_lock);
}

static void __init zx_top_clocks_init_common(struct device_node *np, bool is_133)
{
	struct clk_hw_onecell_data *data;
	void __iomem *base;
	int i;

	base = of_iomap(np, 0);
	if (!base) {
		pr_err("%pOF: failed to map topcrm registers\n", np);
		return;
	}

	data = kzalloc(struct_size(data, hws, 0x50), GFP_KERNEL);
	if (!data)
		return;
	data->num = 0x50;
	for (i = 0; i < data->num; i++)
		data->hws[i] = ERR_PTR(-ENOENT);

	data->hws[0x00] = zx_reg_fixed("osc25m", NULL, 0, 25000000);
	for (i = 0; i < ARRAY_SIZE(top_fixed_rates); i++) {
		const struct zx_fixed_rate_def *d = &top_fixed_rates[i];

		data->hws[d->idx] = zx_reg_fixed(d->name, d->parent, 0, d->rate);
	}

	if (is_133) {
		zx_reg_fixed("clk142m857", "osc25m", 0, 142857143);
		zx_reg_fixed("clk156m25", "osc25m", 0, 156250000);
		zx_reg_fixed("clk172m", "osc25m", 0, 172000000);
		zx_reg_fixed("clk344m", "osc25m", 0, 344000000);
		zx_reg_fixed("clk550m", "osc25m", 0, 550000000);
		zx_reg_fixed("clk625m", "osc25m", 0, 625000000);
		zx_reg_fixed("clk688m", "osc25m", 0, 688000000);
	}

	data->hws[0x14] = clk_hw_register_mux(NULL, "sys_aclk",
		sys_aclk_parents, ARRAY_SIZE(sys_aclk_parents),
		CLK_IGNORE_UNUSED, base + 0x00, 0, 2, 0, &zx279132_clk_lock);
	data->hws[0x15] = clk_hw_register_mux(NULL, "a53_mclk",
		a53_mclk_parents, ARRAY_SIZE(a53_mclk_parents),
		CLK_IGNORE_UNUSED, base + 0x04, 0, 3, 0, &zx279132_clk_lock);
	if (is_133) {
		data->hws[0x16] = clk_hw_register_mux(NULL, "cci_aclk",
			cci_aclk_133_parents, ARRAY_SIZE(cci_aclk_133_parents),
			CLK_IGNORE_UNUSED, base + 0x04, 4, 3, 0,
			&zx279132_clk_lock);
		data->hws[0x17] = clk_hw_register_mux(NULL, "spifc_wclk_mux",
			spifc_wclk_133_parents,
			ARRAY_SIZE(spifc_wclk_133_parents),
			CLK_IGNORE_UNUSED, base + 0x08, 8, 3, 0,
			&zx279132_clk_lock);
	} else {
		data->hws[0x16] = clk_hw_register_mux(NULL, "cci_aclk",
			cci_aclk_parents, ARRAY_SIZE(cci_aclk_parents),
			CLK_IGNORE_UNUSED, base + 0x04, 4, 2, 0,
			&zx279132_clk_lock);
		data->hws[0x17] = clk_hw_register_mux(NULL, "spifc_wclk_mux",
			spifc_wclk_parents, ARRAY_SIZE(spifc_wclk_parents),
			CLK_IGNORE_UNUSED, base + 0x08, 8, 2, 0,
			&zx279132_clk_lock);
	}

	data->hws[0x18] = clk_hw_register_divider_table(NULL, "sys_hclk",
		"sys_aclk", CLK_IGNORE_UNUSED, base + 0x5c, 0, 2, 0,
		sys_div_table, &zx279132_clk_lock);
	data->hws[0x19] = clk_hw_register_divider_table(NULL, "sys_pclk",
		"sys_aclk", CLK_IGNORE_UNUSED, base + 0x5c, 4, 2, 0,
		sys_div_table, &zx279132_clk_lock);
	if (is_133) {
		data->hws[0x1a] = clk_hw_register_divider(NULL, "clk1m22",
			"clk50m", CLK_IGNORE_UNUSED, base + 0x58, 0, 6, 0,
			&zx279132_clk_lock);
	} else {
		data->hws[0x1a] = clk_hw_register_divider(NULL, "clk5m",
			"clk50m", CLK_IGNORE_UNUSED, base + 0x58, 0, 5, 0,
			&zx279132_clk_lock);
	}
	data->hws[0x1b] = clk_hw_register_divider(NULL, "clk80m",
		"clk400m", CLK_IGNORE_UNUSED, base + 0x58, 8, 5, 0,
		&zx279132_clk_lock);

	for (i = 0; i < ARRAY_SIZE(top_gates); i++) {
		const struct zx_gate_def *g = &top_gates[i];
		const char *parent = (is_133 && g->idx == 0x36) ?
				     "clk1m22" : g->parent;

		data->hws[g->idx] = zx_reg_gate(g->name, parent,
						base + g->reg, g->bit);
	}

	of_clk_add_hw_provider(np, of_clk_hw_onecell_get, data);
}

static void __init zx279132_top_clocks_init(struct device_node *np)
{
	zx_top_clocks_init_common(np, false);
}
CLK_OF_DECLARE(zx279132_topcrm, "zte,zx279132-topcrm", zx279132_top_clocks_init);

static void __init zx279133_top_clocks_init(struct device_node *np)
{
	zx_top_clocks_init_common(np, true);
}
CLK_OF_DECLARE(zx279133_topcrm, "zte,zx279133-topcrm", zx279133_top_clocks_init);

static const char * const lsp0_uart_parents[] = { "lsp0_25m", "lsp0_100m" };

static void __init zx279132_lsp0_clocks_init(struct device_node *np)
{
	struct clk_hw_onecell_data *data;
	void __iomem *base;
	int i;

	base = of_iomap(np, 0);
	if (!base) {
		pr_err("zx279132-lsp0crpm: failed to map registers\n");
		return;
	}

	data = kzalloc(struct_size(data, hws, 0x10), GFP_KERNEL);
	if (!data)
		return;
	data->num = 0x10;
	for (i = 0; i < data->num; i++)
		data->hws[i] = ERR_PTR(-ENOENT);

	/* uart0 @ +0x24 */
	data->hws[0x00] = clk_hw_register_mux(NULL, "uart0_wclk_sel",
		lsp0_uart_parents, ARRAY_SIZE(lsp0_uart_parents),
		CLK_IGNORE_UNUSED, base + 0x24, 9, 1, 0, &zx279132_clk_lock);
	data->hws[0x01] = zx_reg_gate("uart0_wclk", "uart0_wclk_sel",
				      base + 0x24, 1);
	data->hws[0x02] = zx_reg_gate("uart0_pclk", "lsp0_pclk",
				      base + 0x24, 0);

	/* uart1 @ +0x28 */
	data->hws[0x03] = clk_hw_register_mux(NULL, "uart1_wclk_sel",
		lsp0_uart_parents, ARRAY_SIZE(lsp0_uart_parents),
		CLK_IGNORE_UNUSED, base + 0x28, 9, 1, 0, &zx279132_clk_lock);
	data->hws[0x04] = zx_reg_gate("uart1_wclk", "uart1_wclk_sel",
				      base + 0x28, 1);
	data->hws[0x05] = zx_reg_gate("uart1_pclk", "lsp0_pclk",
				      base + 0x28, 0);

	/* spifc @ +0x2c */
	data->hws[0x06] = clk_hw_register_divider(NULL, "sfc_wclk_div",
		"spifc_wclk", CLK_IGNORE_UNUSED, base + 0x2c, 11, 4, 0,
		&zx279132_clk_lock);
	data->hws[0x07] = zx_reg_gate("sfc_wclk", "sfc_wclk_div",
				      base + 0x2c, 1);
	data->hws[0x08] = zx_reg_gate("sfc_pclk", "lsp0_pclk",
				      base + 0x2c, 0);

	of_clk_add_hw_provider(np, of_clk_hw_onecell_get, data);
}
CLK_OF_DECLARE(zx279132_lsp0crpm, "zte,zx279132-lsp0crpm", zx279132_lsp0_clocks_init);

static const char * const lsp1_i2c_parents[] = { "lsp1_25m", "lsp1_100m" };

static void __init zx279132_lsp1_clocks_init(struct device_node *np)
{
	struct clk_hw_onecell_data *data;
	void __iomem *base;
	int i;

	base = of_iomap(np, 0);
	if (!base) {
		pr_err("zx279132-lsp1crpm: failed to map registers\n");
		return;
	}

	data = kzalloc(struct_size(data, hws, 0x14), GFP_KERNEL);
	if (!data)
		return;
	data->num = 0x14;
	for (i = 0; i < data->num; i++)
		data->hws[i] = ERR_PTR(-ENOENT);

	/* Ensure MDIO0 reset is deasserted and MDC divider = 40 (2.5 MHz) */
	writel(0x0001381b, base + 0x04);
	/* Ensure SSP0 reset is deasserted, clocks enabled, div = 3 (25 MHz) */
	writel(0x3010181b, base + 0x14);

	/* mdio0 @ +0x04 */
	data->hws[0x00] = clk_hw_register_divider(NULL, "mdio0_wclk_div",
		"lsp1_100m", CLK_IGNORE_UNUSED, base + 0x04, 11, 7, 0,
		&zx279132_clk_lock);
	data->hws[0x01] = zx_reg_gate("mdio0_wclk", "mdio0_wclk_div",
				      base + 0x04, 1);
	data->hws[0x02] = zx_reg_gate("mdio0_pclk", "lsp1_pclk",
				      base + 0x04, 0);

	/* mdio1 @ +0x08 */
	data->hws[0x03] = clk_hw_register_divider(NULL, "mdio1_wclk_div",
		"lsp1_100m", CLK_IGNORE_UNUSED, base + 0x08, 11, 7, 0,
		&zx279132_clk_lock);
	data->hws[0x04] = zx_reg_gate("mdio1_wclk", "mdio1_wclk_div",
				      base + 0x08, 1);
	data->hws[0x05] = zx_reg_gate("mdio1_pclk", "lsp1_pclk",
				      base + 0x08, 0);

	/* i2c0 @ +0x0c */
	data->hws[0x06] = clk_hw_register_mux(NULL, "i2c0_wclk_sel",
		lsp1_i2c_parents, ARRAY_SIZE(lsp1_i2c_parents),
		CLK_IGNORE_UNUSED, base + 0x0c, 9, 1, 0, &zx279132_clk_lock);
	data->hws[0x07] = zx_reg_gate("i2c0_wclk", "i2c0_wclk_sel",
				      base + 0x0c, 1);
	data->hws[0x08] = zx_reg_gate("i2c0_pclk", "lsp1_pclk",
				      base + 0x0c, 0);

	/* i2c1 @ +0x10 */
	data->hws[0x09] = clk_hw_register_mux(NULL, "i2c1_wclk_sel",
		lsp1_i2c_parents, ARRAY_SIZE(lsp1_i2c_parents),
		CLK_IGNORE_UNUSED, base + 0x10, 9, 1, 0, &zx279132_clk_lock);
	data->hws[0x0a] = zx_reg_gate("i2c1_wclk", "i2c1_wclk_sel",
				      base + 0x10, 1);
	data->hws[0x0b] = zx_reg_gate("i2c1_pclk", "lsp1_pclk",
				      base + 0x10, 0);

	/* ssp0 @ +0x14 */
	data->hws[0x0c] = clk_hw_register_divider(NULL, "ssp0_wclk_div",
		"lsp1_100m", CLK_IGNORE_UNUSED, base + 0x14, 11, 6, 0,
		&zx279132_clk_lock);
	data->hws[0x0d] = zx_reg_gate("ssp0_wclk", "ssp0_wclk_div",
				      base + 0x14, 1);
	data->hws[0x0e] = zx_reg_gate("ssp0_pclk", "lsp1_pclk",
				      base + 0x14, 0);

	of_clk_add_hw_provider(np, of_clk_hw_onecell_get, data);
}
CLK_OF_DECLARE(zx279132_lsp1crpm, "zte,zx279132-lsp1crpm", zx279132_lsp1_clocks_init);
