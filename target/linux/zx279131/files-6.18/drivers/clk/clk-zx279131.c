// SPDX-License-Identifier: GPL-2.0-only
/*
 * Clock driver for ZTE ZX279131 SoC (topcrm, lsp0crpm, lsp1crpm)
 */

#include <linux/clk-provider.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

static DEFINE_SPINLOCK(zx279131_clk_lock);

static const struct clk_div_table matrix_div_table[] = {
	{ 0, 1 },
	{ 1, 2 },
	{ 3, 4 },
	{ 0, 0 },
};

static const char * const top_mux_default_parents[] = {
	"main_clk", "clk_100m", "clk_200m", "clk_500m"
};

static const char * const a53_cpu_parents[] = {
	"main_clk", "clk_450m", "clk_900m", "clk_1200m"
};

static const char * const a53_cci_parents[] = {
	"main_clk", "clk_225m", "clk_450m", "clk_625m"
};

static const char * const matrix_aclk_parents[] = {
	"main_clk", "clk_100m", "clk_200m", "clk_333m"
};

static const char * const nand_wclk_parents[] = {
	"main_clk", "clk_100m"
};

static const char * const temp_sensor_parents[] = {
	"main_clk", "clk_32k768", "clk_1m", "clk_4m"
};

struct zx_fixed_rate_def {
	u8 idx;
	const char *name;
	const char *parent;
	unsigned long rate;
};

static const struct zx_fixed_rate_def top_fixed_rates[] __initconst = {
	{ 0x01, "clk_32k768",    "main_clk", 32768 },
	{ 0x02, "clk_1m",        "main_clk", 1000000 },
	{ 0x03, "clk_2m",        "main_clk", 2000000 },
	{ 0x04, "clk_4m",        "main_clk", 4000000 },
	{ 0x05, "clk_12m5",      "main_clk", 12500000 },
	{ 0x06, "clk_20m",       "main_clk", 20000000 },
	{ 0x07, "clk_49m152",    "main_clk", 49152000 },
	{ 0x08, "clk_83m5",      "main_clk", 83500000 },
	{ 0x09, "clk_100m",      "main_clk", 100000000 },
	{ 0x0a, "clk_125m",      "main_clk", 125000000 },
	{ 0x0b, "clk_155m",      "main_clk", 155000000 },
	{ 0x0c, "clk_156m25",    "main_clk", 156250000 },
	{ 0x0d, "clk_167m",      "main_clk", 167000000 },
	{ 0x0e, "clk_200m",      "main_clk", 200000000 },
	{ 0x0f, "clk_225m",      "main_clk", 225000000 },
	{ 0x10, "clk_250m",      "main_clk", 250000000 },
	{ 0x11, "clk_312m",      "main_clk", 312000000 },
	{ 0x12, "clk_333m",      "main_clk", 333000000 },
	{ 0x13, "clk_450m",      "main_clk", 450000000 },
	{ 0x14, "clk_500m",      "main_clk", 500000000 },
	{ 0x15, "ddr_clk_533m",  "main_clk", 533000000 },
	{ 0x16, "clk_625m",      "main_clk", 625000000 },
	{ 0x17, "ddr_clk_667m",  "main_clk", 667000000 },
	{ 0x18, "clk_700m",      "main_clk", 700000000 },
	{ 0x19, "ddr_clk_800m",  "main_clk", 800000000 },
	{ 0x1a, "clk_900m",      "main_clk", 900000000 },
	{ 0x1b, "ddr_clk_1066m", "main_clk", 1066000000 },
	{ 0x1c, "clk_1200m",     "main_clk", 1200000000 },
};

struct zx_gate_def {
	u8 idx;
	const char *name;
	const char *parent;
	u16 reg;
	u8 bit;
};

static const struct zx_gate_def top_gates[] __initconst = {
	{ 0x25, "nand_ahb_hclk",      "matrix_hclk", 0x60, 15 },
	{ 0x27, "sdmmc_wclk",         "sdmmc_wclk_div", 0x60, 19 },
	{ 0x28, "sdmmc_ahb_hclk",     "matrix_hclk", 0x60, 18 },
	{ 0x29, "sdmmc_cdett_clk",    "clk_32k768",  0x60, 17 },
	{ 0x2a, "lsp0_100m_wclk",     "clk_100m",    0x60, 13 },
	{ 0x2b, "lsp0_apb_pclk",      "matrix_pclk", 0x60, 12 },
	{ 0x2c, "lsp0_25m_wclk",      "main_clk",    0x60, 11 },
	{ 0x2d, "lsp0_32k_wclk",      "clk_32k768",  0x60, 10 },
	{ 0x2e, "lsp1_100m_wclk",     "clk_100m",    0x60, 7 },
	{ 0x2f, "lsp1_49m152_wclk",   "clk_49m152",  0x60, 6 },
	{ 0x30, "lsp1_apb_pclk",      "matrix_pclk", 0x60, 5 },
	{ 0x31, "lsp1_axi_aclk",      "matrix_aclk", 0x60, 8 },
	{ 0x32, "lsp1_25m_wclk",      "main_clk",    0x60, 4 },
	{ 0x33, "lsp1_32k_wclk",      "clk_32k768",  0x60, 3 },
	{ 0x34, "pcie0_aclk",         "matrix_aclk", 0x64, 10 },
	{ 0x35, "pcie0_aux_clk",      "main_clk",    0x64, 9 },
	{ 0x36, "pcie0_apb_pclk",     "matrix_pclk", 0x64, 8 },
	{ 0x38, "pcie1_aclk",         "matrix_aclk", 0x64, 7 },
	{ 0x39, "pcie1_aux_clk",      "main_clk",    0x64, 6 },
	{ 0x3a, "pcie1_apb_pclk",     "matrix_pclk", 0x64, 5 },
	{ 0x3c, "usb0_ahb_hclk",      "matrix_hclk", 0x64, 0 },
	{ 0x3d, "usb0_apb_pclk",      "matrix_pclk", 0x64, 21 },
	{ 0x3f, "usb1_bus_clk_early", "matrix_aclk", 0x64, 4 },
	{ 0x40, "usb1_suspend_clk",   "clk_32k768",  0x64, 2 },
	{ 0x41, "usb1_ref_clk",       "main_clk",    0x64, 3 },
	{ 0x42, "usb1_ref_alt_clk",   "main_clk",    0x64, 20 },
	{ 0x43, "usb1_apb_pclk",      "matrix_pclk", 0x64, 1 },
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
				    reg, bit, 0, &zx279131_clk_lock);
}

static void __init zx279131_top_clocks_init(struct device_node *np)
{
	struct clk_hw_onecell_data *data;
	void __iomem *base;
	int i;

	base = of_iomap(np, 0);
	if (!base) {
		pr_err("zx279131-topcrm: failed to map registers\n");
		return;
	}

	data = kzalloc(struct_size(data, hws, 0x45), GFP_KERNEL);
	if (!data)
		return;
	data->num = 0x45;
	for (i = 0; i < data->num; i++)
		data->hws[i] = ERR_PTR(-ENOENT);

	data->hws[0x00] = zx_reg_fixed("main_clk", NULL, 0, 25000000);
	for (i = 0; i < ARRAY_SIZE(top_fixed_rates); i++) {
		const struct zx_fixed_rate_def *d = &top_fixed_rates[i];

		data->hws[d->idx] = zx_reg_fixed(d->name, d->parent, 0, d->rate);
	}

	data->hws[0x1d] = clk_hw_register_mux(NULL, "a53_cpu_clk_sel",
		a53_cpu_parents, ARRAY_SIZE(a53_cpu_parents),
		CLK_IGNORE_UNUSED, base + 0x0c, 9, 2, 0, &zx279131_clk_lock);
	data->hws[0x1e] = clk_hw_register_mux(NULL, "a53_cci_clk_sel",
		a53_cci_parents, ARRAY_SIZE(a53_cci_parents),
		CLK_IGNORE_UNUSED, base + 0x0c, 14, 2, 0, &zx279131_clk_lock);
	data->hws[0x1f] = clk_hw_register_mux(NULL, "matrix_aclk_sel",
		matrix_aclk_parents, ARRAY_SIZE(matrix_aclk_parents),
		CLK_IGNORE_UNUSED, base + 0x0c, 11, 2, 0, &zx279131_clk_lock);

	data->hws[0x20] = clk_hw_register_fixed_factor(NULL, "matrix_aclk",
		"matrix_aclk_sel", 0, 1, 1);
	data->hws[0x21] = clk_hw_register_divider_table(NULL, "matrix_hclk",
		"matrix_aclk", 0, base + 0x10, 2, 2, 0, matrix_div_table,
		&zx279131_clk_lock);
	data->hws[0x22] = clk_hw_register_divider_table(NULL, "matrix_pclk",
		"matrix_aclk", 0, base + 0x10, 4, 2, 0, matrix_div_table,
		&zx279131_clk_lock);

	data->hws[0x24] = clk_hw_register_mux(NULL, "nand_wclk",
		nand_wclk_parents, ARRAY_SIZE(nand_wclk_parents),
		CLK_IGNORE_UNUSED, base + 0x0c, 8, 1, 0, &zx279131_clk_lock);
	data->hws[0x26] = clk_hw_register_divider(NULL, "sdmmc_wclk_div",
		"clk_100m", 0, base + 0x10, 8, 4, 0, &zx279131_clk_lock);

	for (i = 0; i < ARRAY_SIZE(top_gates); i++) {
		const struct zx_gate_def *g = &top_gates[i];

		data->hws[g->idx] = zx_reg_gate(g->name, g->parent,
						base + g->reg, g->bit);
	}

	data->hws[0x37] = clk_hw_register_fixed_factor(NULL, "pcie0_refclk",
		"clk_100m", 0, 1, 1);
	data->hws[0x3b] = clk_hw_register_fixed_factor(NULL, "pcie1_refclk",
		"clk_100m", 0, 1, 1);
	data->hws[0x3e] = clk_hw_register_fixed_factor(NULL, "usb0_clkcore",
		"clk_100m", 0, 1, 1);
	data->hws[0x44] = clk_hw_register_mux(NULL, "temp_sensor_clk_sel",
		temp_sensor_parents, ARRAY_SIZE(temp_sensor_parents),
		CLK_IGNORE_UNUSED, base + 0x0c, 6, 2, 0, &zx279131_clk_lock);

	of_clk_add_hw_provider(np, of_clk_hw_onecell_get, data);
	(void)top_mux_default_parents;
}
CLK_OF_DECLARE(zx279131_topcrm, "zte,zx279131-topcrm", zx279131_top_clocks_init);

static const char * const timer_parents[] = { "lsp0_32k_wclk", "timer0_wclk_div" };
static const char * const uart_parents[] = { "lsp0_25m_wclk", "lsp0_100m_wclk" };

static void __init zx279131_lsp0_clocks_init(struct device_node *np)
{
	struct clk_hw_onecell_data *data;
	void __iomem *base;
	int i;

	base = of_iomap(np, 0);
	if (!base) {
		pr_err("zx279131-lsp0crpm: failed to map registers\n");
		return;
	}

	data = kzalloc(struct_size(data, hws, 0x3b), GFP_KERNEL);
	if (!data)
		return;
	data->num = 0x3b;
	for (i = 0; i < data->num; i++)
		data->hws[i] = ERR_PTR(-ENOENT);

	for (i = 0; i < 12; i++) {
		char n_div[24], n_sel[24], n_w[24], n_p[24];
		const char *mux_p[2];
		u32 off = 0x04 + i * 4;
		int idx = i * 4;

		snprintf(n_div, sizeof(n_div), "timer%d_wclk_div", i);
		snprintf(n_sel, sizeof(n_sel), "timer%d_wclk_sel", i);
		snprintf(n_w, sizeof(n_w), "timer%d_wclk", i);
		snprintf(n_p, sizeof(n_p), "timer%d_pclk", i);

		data->hws[idx] = clk_hw_register_divider(NULL, n_div,
			"lsp0_25m_wclk", 0, base + off, 11, 4, 0,
			&zx279131_clk_lock);
		mux_p[0] = "lsp0_32k_wclk";
		mux_p[1] = kstrdup(n_div, GFP_KERNEL);
		data->hws[idx + 1] = clk_hw_register_mux(NULL, n_sel,
			mux_p, 2, CLK_IGNORE_UNUSED, base + off, 4, 1, 0,
			&zx279131_clk_lock);
		data->hws[idx + 2] = zx_reg_gate(n_w, n_sel, base + off, 1);
		data->hws[idx + 3] = zx_reg_gate(n_p, "lsp0_apb_pclk",
						 base + off, 0);
	}
	(void)timer_parents;

	/* uart0: 0x30/0x31/0x32 at +0x34 */
	data->hws[0x30] = clk_hw_register_mux(NULL, "uart0_wclk_sel",
		uart_parents, ARRAY_SIZE(uart_parents),
		CLK_IGNORE_UNUSED, base + 0x34, 9, 1, 0, &zx279131_clk_lock);
	data->hws[0x31] = zx_reg_gate("uart0_wclk", "uart0_wclk_sel",
				      base + 0x34, 1);
	data->hws[0x32] = zx_reg_gate("uart0_pclk", "lsp0_apb_pclk",
				      base + 0x34, 0);

	/* uart1: 0x33/0x34/0x35 at +0x38 */
	data->hws[0x33] = clk_hw_register_mux(NULL, "uart1_wclk_sel",
		uart_parents, ARRAY_SIZE(uart_parents),
		CLK_IGNORE_UNUSED, base + 0x38, 9, 1, 0, &zx279131_clk_lock);
	data->hws[0x34] = zx_reg_gate("uart1_wclk", "uart1_wclk_sel",
				      base + 0x38, 1);
	data->hws[0x35] = zx_reg_gate("uart1_pclk", "lsp0_apb_pclk",
				      base + 0x38, 0);

	/* spi/spifc: 0x37/0x38/0x39 at +0x3c */
	data->hws[0x37] = clk_hw_register_divider(NULL, "spi_wclk_div",
		"lsp0_100m_wclk", 0, base + 0x3c, 11, 6, 0,
		&zx279131_clk_lock);
	data->hws[0x38] = zx_reg_gate("spi_wclk", "spi_wclk_div",
				      base + 0x3c, 7);
	data->hws[0x39] = zx_reg_gate("spi_pclk", "lsp0_apb_pclk",
				      base + 0x3c, 6);

	/* gpio: 0x3a at +0x40 */
	data->hws[0x3a] = zx_reg_gate("gpio_pclk", "lsp0_apb_pclk",
				      base + 0x40, 0);

	of_clk_add_hw_provider(np, of_clk_hw_onecell_get, data);
}
CLK_OF_DECLARE(zx279131_lsp0crpm, "zte,zx279131-lsp0crpm", zx279131_lsp0_clocks_init);

static const char * const i2c_parents[] = { "lsp1_25m_wclk", "lsp1_100m_wclk" };
static const char * const ssp_parents[] = { "lsp1_25m_wclk", "lsp1_100m_wclk" };
static const char * const wdt_parents[] = { "lsp1_32k_wclk", "lsp1_25m_wclk" };

static void __init zx279131_lsp1_clocks_init(struct device_node *np)
{
	struct clk_hw_onecell_data *data;
	void __iomem *base;
	int i;

	base = of_iomap(np, 0);
	if (!base) {
		pr_err("zx279131-lsp1crpm: failed to map registers\n");
		return;
	}

	data = kzalloc(struct_size(data, hws, 0x28), GFP_KERNEL);
	if (!data)
		return;
	data->num = 0x28;
	for (i = 0; i < data->num; i++)
		data->hws[i] = ERR_PTR(-ENOENT);

	data->hws[0x00] = clk_hw_register_divider(NULL, "mdio0_wclk_div",
		"lsp1_100m_wclk", 0, base + 0x04, 11, 7, 0, &zx279131_clk_lock);
	data->hws[0x01] = zx_reg_gate("mdio0_wclk", "mdio0_wclk_div", base + 0x04, 1);
	data->hws[0x02] = zx_reg_gate("mdio0_pclk", "lsp1_apb_pclk", base + 0x04, 0);

	data->hws[0x03] = clk_hw_register_divider(NULL, "mdio1_wclk_div",
		"lsp1_100m_wclk", 0, base + 0x08, 11, 7, 0, &zx279131_clk_lock);
	data->hws[0x04] = zx_reg_gate("mdio1_wclk", "mdio1_wclk_div", base + 0x08, 1);
	data->hws[0x05] = zx_reg_gate("mdio1_pclk", "lsp1_apb_pclk", base + 0x08, 0);

	data->hws[0x06] = clk_hw_register_mux(NULL, "i2c0_wclk_sel", i2c_parents,
		2, CLK_IGNORE_UNUSED, base + 0x0c, 9, 1, 0, &zx279131_clk_lock);
	data->hws[0x07] = zx_reg_gate("i2c0_wclk", "i2c0_wclk_sel", base + 0x0c, 1);
	data->hws[0x08] = zx_reg_gate("i2c0_pclk", "lsp1_apb_pclk", base + 0x0c, 0);

	data->hws[0x09] = clk_hw_register_mux(NULL, "i2c1_wclk_sel", i2c_parents,
		2, CLK_IGNORE_UNUSED, base + 0x10, 9, 1, 0, &zx279131_clk_lock);
	data->hws[0x0a] = zx_reg_gate("i2c1_wclk", "i2c1_wclk_sel", base + 0x10, 1);
	data->hws[0x0b] = zx_reg_gate("i2c1_pclk", "lsp1_apb_pclk", base + 0x10, 0);

	data->hws[0x0c] = clk_hw_register_divider(NULL, "usim_wclk_div",
		"lsp1_25m_wclk", 0, base + 0x14, 11, 4, 0, &zx279131_clk_lock);
	data->hws[0x0d] = zx_reg_gate("usim_wclk", "usim_wclk_div", base + 0x14, 1);
	data->hws[0x0e] = zx_reg_gate("usim_pclk", "lsp1_apb_pclk", base + 0x14, 0);

	data->hws[0x0f] = clk_hw_register_mux(NULL, "ssp0_wclk_sel", ssp_parents,
		2, CLK_IGNORE_UNUSED, base + 0x18, 4, 1, 0, &zx279131_clk_lock);
	data->hws[0x10] = clk_hw_register_divider(NULL, "ssp0_wclk_div",
		"ssp0_wclk_sel", 0, base + 0x18, 11, 4, 0, &zx279131_clk_lock);
	data->hws[0x11] = zx_reg_gate("ssp0_wclk", "ssp0_wclk_div", base + 0x18, 1);
	data->hws[0x12] = zx_reg_gate("ssp0_pclk", "lsp1_apb_pclk", base + 0x18, 0);

	data->hws[0x13] = clk_hw_register_mux(NULL, "ssp1_wclk_sel", ssp_parents,
		2, CLK_IGNORE_UNUSED, base + 0x1c, 4, 1, 0, &zx279131_clk_lock);
	data->hws[0x14] = clk_hw_register_divider(NULL, "ssp1_wclk_div",
		"ssp1_wclk_sel", 0, base + 0x1c, 11, 4, 0, &zx279131_clk_lock);
	data->hws[0x15] = zx_reg_gate("ssp1_wclk", "ssp1_wclk_div", base + 0x1c, 1);
	data->hws[0x16] = zx_reg_gate("ssp1_pclk", "lsp1_apb_pclk", base + 0x1c, 0);

	data->hws[0x17] = clk_hw_register_divider(NULL, "tdm_wclk_div",
		"lsp1_49m152_wclk", 0, base + 0x28, 11, 6, 0, &zx279131_clk_lock);
	data->hws[0x1d] = zx_reg_gate("tdm_aclk", "lsp1_axi_aclk", base + 0x28, 2);
	data->hws[0x1e] = zx_reg_gate("tdm_wclk", "tdm_wclk_div", base + 0x28, 1);
	data->hws[0x1f] = zx_reg_gate("tdm_pclk", "lsp1_apb_pclk", base + 0x28, 0);

	data->hws[0x18] = zx_reg_gate("zsi_pcm_wclk", "tdm_wclk", base + 0x20, 1);
	data->hws[0x19] = zx_reg_gate("zsi_fastclk", "lsp1_49m152_wclk", base + 0x20, 0);

	data->hws[0x1a] = clk_hw_register_divider(NULL, "isi_pswclk_div",
		"lsp1_49m152_wclk", 0, base + 0x24, 11, 4, 0, &zx279131_clk_lock);
	data->hws[0x1b] = zx_reg_gate("isi_pcm_wclk", "tdm_wclk", base + 0x24, 1);
	data->hws[0x1c] = zx_reg_gate("isi_pswclk", "isi_pswclk_div", base + 0x24, 0);

	data->hws[0x20] = clk_hw_register_divider(NULL, "wdt0_wclk_div",
		"lsp1_25m_wclk", 0, base + 0x2c, 11, 10, 0, &zx279131_clk_lock);
	data->hws[0x21] = clk_hw_register_mux(NULL, "wdt0_wclk_sel", wdt_parents,
		2, CLK_IGNORE_UNUSED, base + 0x2c, 9, 1, 0, &zx279131_clk_lock);
	data->hws[0x22] = zx_reg_gate("wdt0_wclk", "wdt0_wclk_sel", base + 0x2c, 1);
	data->hws[0x23] = zx_reg_gate("wdt0_pclk", "lsp1_apb_pclk", base + 0x2c, 0);

	data->hws[0x24] = clk_hw_register_divider(NULL, "wdt1_wclk_div",
		"lsp1_25m_wclk", 0, base + 0x30, 11, 10, 0, &zx279131_clk_lock);
	data->hws[0x25] = clk_hw_register_mux(NULL, "wdt1_wclk_sel", wdt_parents,
		2, CLK_IGNORE_UNUSED, base + 0x30, 9, 1, 0, &zx279131_clk_lock);
	data->hws[0x26] = zx_reg_gate("wdt1_wclk", "wdt1_wclk_sel", base + 0x30, 1);
	data->hws[0x27] = zx_reg_gate("wdt1_pclk", "lsp1_apb_pclk", base + 0x30, 0);

	of_clk_add_hw_provider(np, of_clk_hw_onecell_get, data);
}
CLK_OF_DECLARE(zx279131_lsp1crpm, "zte,zx279131-lsp1crpm", zx279131_lsp1_clocks_init);
