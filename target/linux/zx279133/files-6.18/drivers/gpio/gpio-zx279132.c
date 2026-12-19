// SPDX-License-Identifier: GPL-2.0-only
/*
 * GPIO controller driver for ZTE ZX279132 SoC
 */

#include <linux/bitops.h>
#include <linux/clk.h>
#include <linux/delay.h>
#include <linux/gpio/consumer.h>
#include <linux/gpio/driver.h>
#include <linux/init.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqchip/chained_irq.h>
#include <linux/mod_devicetable.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/spinlock.h>

#define ZX_GPIO_BANKS		5
#define ZX_GPIO_PINS_PER_BANK	16
#define ZX_GPIO_NR		72
#define ZX_GPIO_BANK_STRIDE	0x40
#define ZX_PINMUX_REGS		6

#define ZX_GPIO_DIR		0x00
#define ZX_GPIO_INT_LEVEL	0x04
#define ZX_GPIO_INT_POL		0x08
#define ZX_GPIO_INT_RISE	0x0c
#define ZX_GPIO_INT_FALL	0x10
#define ZX_GPIO_IN_VAL		0x14
#define ZX_GPIO_OUT_SET		0x18
#define ZX_GPIO_OUT_CLR		0x1c
#define ZX_GPIO_INT_MASK	0x28
#define ZX_GPIO_INT_EN		0x2c
#define ZX_GPIO_INT_STAT	0x30
#define ZX_GPIO_INT_CLR		0x34

struct zx279132_gpio {
	struct gpio_chip gc;
	void __iomem *base;
	raw_spinlock_t lock;
};

static void __iomem *zx279132_bank_base(struct zx279132_gpio *chip,
					unsigned int offset)
{
	return chip->base + (offset >> 4) * ZX_GPIO_BANK_STRIDE;
}

static u16 zx279132_pin_bit(unsigned int offset)
{
	return BIT(offset & (ZX_GPIO_PINS_PER_BANK - 1));
}

static int zx279132_gpio_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);

	if (readw(bank + ZX_GPIO_DIR) & bit)
		return GPIO_LINE_DIRECTION_OUT;

	return GPIO_LINE_DIRECTION_IN;
}

static int zx279132_gpio_direction_input(struct gpio_chip *gc, unsigned int offset)
{
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);
	unsigned long flags;
	u16 dir;

	raw_spin_lock_irqsave(&chip->lock, flags);
	dir = readw(bank + ZX_GPIO_DIR);
	dir &= ~bit;
	writew(dir, bank + ZX_GPIO_DIR);
	raw_spin_unlock_irqrestore(&chip->lock, flags);

	return 0;
}

static int zx279132_gpio_direction_output(struct gpio_chip *gc,
					  unsigned int offset, int value)
{
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);
	unsigned long flags;
	u16 dir;

	raw_spin_lock_irqsave(&chip->lock, flags);
	writew(bit, bank + (value ? ZX_GPIO_OUT_SET : ZX_GPIO_OUT_CLR));
	dir = readw(bank + ZX_GPIO_DIR);
	dir |= bit;
	writew(dir, bank + ZX_GPIO_DIR);
	raw_spin_unlock_irqrestore(&chip->lock, flags);

	return 0;
}

static int zx279132_gpio_get(struct gpio_chip *gc, unsigned int offset)
{
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);

	return !!(readw(bank + ZX_GPIO_IN_VAL) & bit);
}

static int zx279132_gpio_set(struct gpio_chip *gc, unsigned int offset, int value)
{
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);

	writew(bit, bank + (value ? ZX_GPIO_OUT_SET : ZX_GPIO_OUT_CLR));

	return 0;
}

static void zx279132_irq_ack(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	unsigned int offset = irqd_to_hwirq(d);
	void __iomem *bank = zx279132_bank_base(chip, offset);

	writew(zx279132_pin_bit(offset), bank + ZX_GPIO_INT_CLR);
}

static void zx279132_irq_mask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	unsigned int offset = irqd_to_hwirq(d);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);
	unsigned long flags;
	u16 val;

	raw_spin_lock_irqsave(&chip->lock, flags);
	val = readw(bank + ZX_GPIO_INT_MASK) | bit;
	writew(val, bank + ZX_GPIO_INT_MASK);
	val = readw(bank + ZX_GPIO_INT_EN) & ~bit;
	writew(val, bank + ZX_GPIO_INT_EN);
	raw_spin_unlock_irqrestore(&chip->lock, flags);

	gpiochip_disable_irq(gc, offset);
}

static void zx279132_irq_unmask(struct irq_data *d)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	unsigned int offset = irqd_to_hwirq(d);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);
	unsigned long flags;
	u16 val;

	gpiochip_enable_irq(gc, offset);

	raw_spin_lock_irqsave(&chip->lock, flags);
	val = readw(bank + ZX_GPIO_INT_MASK) & ~bit;
	writew(val, bank + ZX_GPIO_INT_MASK);
	val = readw(bank + ZX_GPIO_INT_EN) | bit;
	writew(val, bank + ZX_GPIO_INT_EN);
	raw_spin_unlock_irqrestore(&chip->lock, flags);
}

static int zx279132_irq_set_type(struct irq_data *d, unsigned int trigger)
{
	struct gpio_chip *gc = irq_data_get_irq_chip_data(d);
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	unsigned int offset = irqd_to_hwirq(d);
	void __iomem *bank = zx279132_bank_base(chip, offset);
	u16 bit = zx279132_pin_bit(offset);
	u16 level, pol, rise, fall;
	unsigned long flags;

	if ((trigger & IRQ_TYPE_LEVEL_MASK) && (trigger & IRQ_TYPE_EDGE_BOTH))
		return -EINVAL;

	raw_spin_lock_irqsave(&chip->lock, flags);

	level = readw(bank + ZX_GPIO_INT_LEVEL);
	pol = readw(bank + ZX_GPIO_INT_POL);
	rise = readw(bank + ZX_GPIO_INT_RISE);
	fall = readw(bank + ZX_GPIO_INT_FALL);

	if (trigger & (IRQ_TYPE_LEVEL_HIGH | IRQ_TYPE_LEVEL_LOW)) {
		level |= bit;
		rise &= ~bit;
		fall &= ~bit;
		if (trigger & IRQ_TYPE_LEVEL_HIGH)
			pol |= bit;
		else
			pol &= ~bit;
		irq_set_handler_locked(d, handle_level_irq);
	} else if (trigger & IRQ_TYPE_EDGE_BOTH) {
		level &= ~bit;
		if (trigger & IRQ_TYPE_EDGE_RISING)
			rise |= bit;
		else
			rise &= ~bit;
		if (trigger & IRQ_TYPE_EDGE_FALLING)
			fall |= bit;
		else
			fall &= ~bit;
		irq_set_handler_locked(d, handle_edge_irq);
	} else {
		raw_spin_unlock_irqrestore(&chip->lock, flags);
		return -EINVAL;
	}

	writew(level, bank + ZX_GPIO_INT_LEVEL);
	writew(pol, bank + ZX_GPIO_INT_POL);
	writew(rise, bank + ZX_GPIO_INT_RISE);
	writew(fall, bank + ZX_GPIO_INT_FALL);

	raw_spin_unlock_irqrestore(&chip->lock, flags);

	return 0;
}

static void zx279132_irq_handler(struct irq_desc *desc)
{
	struct gpio_chip *gc = irq_desc_get_handler_data(desc);
	struct zx279132_gpio *chip = gpiochip_get_data(gc);
	struct irq_chip *irqchip = irq_desc_get_chip(desc);
	unsigned int bank;

	chained_irq_enter(irqchip, desc);

	for (bank = 0; bank < ZX_GPIO_BANKS; bank++) {
		void __iomem *reg = chip->base + bank * ZX_GPIO_BANK_STRIDE;
		unsigned long pending = readw(reg + ZX_GPIO_INT_STAT);
		unsigned int max_pins = (bank == 4) ? 8 : ZX_GPIO_PINS_PER_BANK;
		unsigned int pin;

		if (!pending)
			continue;

		writew((u16)pending, reg + ZX_GPIO_INT_CLR);
		for_each_set_bit(pin, &pending, max_pins)
			generic_handle_domain_irq(gc->irq.domain,
						  bank * ZX_GPIO_PINS_PER_BANK + pin);
	}

	chained_irq_exit(irqchip, desc);
}

static const struct irq_chip zx279132_irq_chip = {
	.name			= "zx279132-gpio",
	.irq_ack		= zx279132_irq_ack,
	.irq_mask		= zx279132_irq_mask,
	.irq_unmask		= zx279132_irq_unmask,
	.irq_set_type		= zx279132_irq_set_type,
	.flags			= IRQCHIP_IMMUTABLE,
	GPIOCHIP_IRQ_RESOURCE_HELPERS,
};

static int zx279132_gpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct zx279132_gpio *chip;
	struct gpio_irq_chip *girq;
	struct clk *clk;
	unsigned int bank;
	int irq, ret;

	chip = devm_kzalloc(dev, sizeof(*chip), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;

	chip->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(chip->base))
		return PTR_ERR(chip->base);

	clk = devm_clk_get_optional_enabled(dev, NULL);
	if (IS_ERR(clk))
		return dev_err_probe(dev, PTR_ERR(clk), "failed to enable clock\n");

	{
		u32 pinmux_vals[ZX_PINMUX_REGS];
		struct resource *pm_res = platform_get_resource(pdev, IORESOURCE_MEM, 1);

		if (pm_res &&
		    !of_property_read_u32_array(dev->of_node, "zte,pinmux-init",
						pinmux_vals, ZX_PINMUX_REGS)) {
			void __iomem *pinmux = ioremap(pm_res->start, resource_size(pm_res));

			if (pinmux) {
				unsigned int i;

				for (i = 0; i < ZX_PINMUX_REGS; i++)
					writel(pinmux_vals[i], pinmux + i * 4);
				iounmap(pinmux);
				dev_info(dev, "initialized %u pinmux registers\n",
					 ZX_PINMUX_REGS);
			}
		}
	}

	raw_spin_lock_init(&chip->lock);

	for (bank = 0; bank < ZX_GPIO_BANKS; bank++) {
		void __iomem *reg = chip->base + bank * ZX_GPIO_BANK_STRIDE;

		writew(0xffff, reg + ZX_GPIO_INT_MASK);
		writew(0x0000, reg + ZX_GPIO_INT_EN);
		writew(0xffff, reg + ZX_GPIO_INT_CLR);
	}

	chip->gc.label = dev_name(dev);
	chip->gc.parent = dev;
	chip->gc.owner = THIS_MODULE;
	chip->gc.request = gpiochip_generic_request;
	chip->gc.free = gpiochip_generic_free;
	chip->gc.get_direction = zx279132_gpio_get_direction;
	chip->gc.direction_input = zx279132_gpio_direction_input;
	chip->gc.direction_output = zx279132_gpio_direction_output;
	chip->gc.get = zx279132_gpio_get;
	chip->gc.set = zx279132_gpio_set;
	chip->gc.base = -1;
	chip->gc.ngpio = ZX_GPIO_NR;

	{
		int nirq = platform_irq_count(pdev);

		if (nirq > ZX_GPIO_BANKS)
			nirq = ZX_GPIO_BANKS;
		if (nirq > 0) {
			unsigned int i;

			girq = &chip->gc.irq;
			gpio_irq_chip_set_chip(girq, &zx279132_irq_chip);
			girq->parent_handler = zx279132_irq_handler;
			girq->num_parents = nirq;
			girq->parents = devm_kcalloc(dev, nirq,
						     sizeof(*girq->parents),
						     GFP_KERNEL);
			if (!girq->parents)
				return -ENOMEM;
			for (i = 0; i < nirq; i++) {
				irq = platform_get_irq(pdev, i);
				if (irq < 0)
					return irq;
				girq->parents[i] = irq;
			}
			girq->default_type = IRQ_TYPE_NONE;
			girq->handler = handle_bad_irq;
		}
	}

	ret = devm_gpiochip_add_data(dev, &chip->gc, chip);
	if (ret)
		return dev_err_probe(dev, ret, "failed to register gpiochip\n");

	dev_info(dev, "ZTE ZX279132 GPIO controller (%u pins)\n", ZX_GPIO_NR);
	return 0;
}

static const struct of_device_id zx279132_gpio_of_match[] = {
	{ .compatible = "zte,zx279132-gpio" },
	{ }
};
MODULE_DEVICE_TABLE(of, zx279132_gpio_of_match);

static struct platform_driver zx279132_gpio_driver = {
	.probe = zx279132_gpio_probe,
	.driver = {
		.name = "zx279132-gpio",
		.of_match_table = zx279132_gpio_of_match,
	},
};

/* 16-bit serial-in parallel-out LED shift-register GPIO expander */
struct zx_shift_gpio {
	struct gpio_chip gc;
	struct gpio_desc *data;
	struct gpio_desc *clk;
	struct gpio_desc *latch;
	struct gpio_desc *reset;
	raw_spinlock_t lock;
	u16 shadow;
};

static void zx_shift_gpio_flush_locked(struct zx_shift_gpio *sg)
{
	unsigned int i;
	u16 val = sg->shadow;

	gpiod_set_value(sg->latch, 0);
	for (i = 0; i < 16; i++) {
		gpiod_set_value(sg->data, (val >> i) & 1U);
		udelay(1);
		gpiod_set_value(sg->clk, 0);
		udelay(1);
		gpiod_set_value(sg->clk, 1);
		udelay(1);
	}
	gpiod_set_value(sg->latch, 1);
}

static int zx_shift_gpio_get_direction(struct gpio_chip *gc, unsigned int offset)
{
	return GPIO_LINE_DIRECTION_OUT;
}

static int zx_shift_gpio_direction_output(struct gpio_chip *gc,
					  unsigned int offset, int value)
{
	struct zx_shift_gpio *sg = gpiochip_get_data(gc);
	unsigned long flags;

	raw_spin_lock_irqsave(&sg->lock, flags);
	if (value)
		sg->shadow |= BIT(offset);
	else
		sg->shadow &= ~BIT(offset);
	zx_shift_gpio_flush_locked(sg);
	raw_spin_unlock_irqrestore(&sg->lock, flags);
	return 0;
}

static int zx_shift_gpio_get(struct gpio_chip *gc, unsigned int offset)
{
	struct zx_shift_gpio *sg = gpiochip_get_data(gc);

	return !!(READ_ONCE(sg->shadow) & BIT(offset));
}

static int zx_shift_gpio_set(struct gpio_chip *gc, unsigned int offset,
			     int value)
{
	return zx_shift_gpio_direction_output(gc, offset, value);
}

static int zx_shift_gpio_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct zx_shift_gpio *sg;
	unsigned long flags;
	int ret;

	sg = devm_kzalloc(dev, sizeof(*sg), GFP_KERNEL);
	if (!sg)
		return -ENOMEM;

	sg->data = devm_gpiod_get(dev, "data", GPIOD_OUT_LOW);
	if (IS_ERR(sg->data))
		return dev_err_probe(dev, PTR_ERR(sg->data),
				     "failed to get data gpio\n");

	sg->clk = devm_gpiod_get(dev, "clk", GPIOD_OUT_LOW);
	if (IS_ERR(sg->clk))
		return dev_err_probe(dev, PTR_ERR(sg->clk),
				     "failed to get clk gpio\n");

	sg->latch = devm_gpiod_get(dev, "latch", GPIOD_OUT_HIGH);
	if (IS_ERR(sg->latch))
		return dev_err_probe(dev, PTR_ERR(sg->latch),
				     "failed to get latch gpio\n");

	sg->reset = devm_gpiod_get_optional(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(sg->reset))
		return dev_err_probe(dev, PTR_ERR(sg->reset),
				     "failed to get reset gpio\n");

	raw_spin_lock_init(&sg->lock);
	sg->shadow = 0xffffU;

	raw_spin_lock_irqsave(&sg->lock, flags);
	zx_shift_gpio_flush_locked(sg);
	raw_spin_unlock_irqrestore(&sg->lock, flags);

	sg->gc.label = dev_name(dev);
	sg->gc.parent = dev;
	sg->gc.owner = THIS_MODULE;
	sg->gc.get_direction = zx_shift_gpio_get_direction;
	sg->gc.direction_output = zx_shift_gpio_direction_output;
	sg->gc.get = zx_shift_gpio_get;
	sg->gc.set = zx_shift_gpio_set;
	sg->gc.base = -1;
	sg->gc.ngpio = 16;

	ret = devm_gpiochip_add_data(dev, &sg->gc, sg);
	if (ret)
		return dev_err_probe(dev, ret,
				     "failed to register shift gpiochip\n");

	dev_info(dev, "ZTE shift-register GPIO expander (16 pins)\n");
	return 0;
}

static const struct of_device_id zx_shift_gpio_of_match[] = {
	{ .compatible = "zte,zx-shift-gpio" },
	{ }
};

static struct platform_driver zx_shift_gpio_driver = {
	.probe = zx_shift_gpio_probe,
	.driver = {
		.name = "zx-shift-gpio",
		.of_match_table = zx_shift_gpio_of_match,
	},
};

static int __init zx279132_gpio_init(void)
{
	int ret;

	ret = platform_driver_register(&zx279132_gpio_driver);
	if (ret)
		return ret;

	return platform_driver_register(&zx_shift_gpio_driver);
}
subsys_initcall(zx279132_gpio_init);
