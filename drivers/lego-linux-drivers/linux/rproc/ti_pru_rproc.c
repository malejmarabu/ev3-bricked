// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (C) 2018 David Lechner <david@lechnology.com>
 *
 * Remoteproc driver for TI Programmable Realtime Unit
 */

#include <linux/bitops.h>
#include <linux/elf.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/remoteproc.h>
#include <linux/regmap.h>
#include <linux/types.h>

#include "../../../drivers/remoteproc/remoteproc_internal.h"

/* control/status registers */
#define TI_PRU_CS_CONTROL	0x0
#define TI_PRU_CS_STATUS	0x4
#define TI_PRU_CS_WAKEUP	0x8
#define TI_PRU_CS_CYCLECNT	0xc

/* control register bits (for TI_PRU_CS_CONTROL) */
#define TI_PRU_CONTROL_PCRESETVAL	GENMASK(31, 16)
#define TI_PRU_CONTROL_RUNSTATE		BIT(15)
#define TI_PRU_CONTROL_SINGLESTEP	BIT(8)
#define TI_PRU_CONTROL_COUNTENABLE	BIT(3)
#define TI_PRU_CONTROL_SLEEPING		BIT(2)
#define TI_PRU_CONTROL_ENABLE		BIT(1)
#define TI_PRU_CONTROL_SOFTRESET	BIT(0)

/* status bits (for TI_PRU_CS_STATUS) */
#define TI_PRU_STATUS_PCOUNTER		GENMASK(15, 0)

#define TI_PRU_IRAM_SIZE		0x1000
#define TI_PRU_DRAM_SIZE		0x2000

/**
 * ti_pru_data - private data for each PRU core
 * @ctrl: regmap of the PRU control/status register
 * @dram: the local PRU data RAM
 * @iram: the local PRU instruction RAM
 * @vq_to_pru_irq: virtualqueue ARM to PRU system event
 * @vq_from_pru_irq: virtualqueue PRU to ARM system event
 */
struct ti_pru_data {
	struct regmap *ctrl;
	void __iomem *dram;
	void __iomem *iram;
	int vq_to_pru_irq;
	int vq_from_pru_irq;
};

static int ti_pru_rproc_start(struct rproc *rproc)
{
	struct ti_pru_data *pru = rproc->priv;
	u32 val, readback_ctrl = 0, readback_status = 0;
	int ret;

	dev_dbg(&rproc->dev, "starting PRU at bootaddr 0x%llx (PC 0x%llx)\n",
			rproc->bootaddr, (rproc->bootaddr >> 2));

	/* First, reset the PRU and set entry PC */
	val = ((rproc->bootaddr >> 2) << 16) & TI_PRU_CONTROL_PCRESETVAL;
	regmap_write(pru->ctrl, TI_PRU_CS_CONTROL, val);

	/* Then enable PRU execution and cycle counter */
	val |= TI_PRU_CONTROL_COUNTENABLE | TI_PRU_CONTROL_ENABLE;
	ret = regmap_write(pru->ctrl, TI_PRU_CS_CONTROL, val);

	regmap_read(pru->ctrl, TI_PRU_CS_CONTROL, &readback_ctrl);
	regmap_read(pru->ctrl, TI_PRU_CS_STATUS, &readback_status);
	dev_dbg(&rproc->dev, "start written val 0x%08x, ret %d, readback CTRL=0x%08x, STATUS=0x%08x\n",
			val, ret, readback_ctrl, readback_status);

	return ret;
}

static int ti_pru_rproc_stop(struct rproc *rproc)
{
	struct ti_pru_data *pru = rproc->priv;
	u32 mask;

	mask = TI_PRU_CONTROL_ENABLE;

	return regmap_write_bits(pru->ctrl, TI_PRU_CS_CONTROL, mask, 0);
}

static void ti_pru_rproc_kick(struct rproc *rproc, int vqid)
{
	struct ti_pru_data *pru = rproc->priv;

	dev_dbg(&rproc->dev, "kick vqid: %d (irq %d)\n", vqid, pru->vq_to_pru_irq);
	irq_set_irqchip_state(pru->vq_to_pru_irq, IRQCHIP_STATE_PENDING, true);
}

/*
 * Device address to virtual address translation for rpmsg / vrings / resource table.
 * All shared data structures live in PRU Data RAM (dram).
 */
static void *ti_pru_rproc_da_to_va(struct rproc *rproc, u64 da, size_t len,
				   bool *is_iomem)
{
	struct ti_pru_data *pru = rproc->priv;

	if (is_iomem)
		*is_iomem = true;

	if (da + len <= TI_PRU_DRAM_SIZE)
		return (__force void *)(pru->dram + da);

	return NULL;
}

/*
 * Custom ELF segment loader:
 * PRU architecture has separate IRAM and DRAM address spaces starting at 0x0.
 * Executable segments (PF_X) must be copied into IRAM, while data segments
 * must be copied into DRAM.
 */
static int ti_pru_rproc_load_elf_segments(struct rproc *rproc,
					  const struct firmware *fw)
{
	struct ti_pru_data *pru = rproc->priv;
	struct device *dev = &rproc->dev;
	struct elf32_hdr *ehdr;
	struct elf32_phdr *phdr;
	int i, ret = 0;
	const u8 *elf_data = fw->data;

	ehdr = (struct elf32_hdr *)elf_data;
	phdr = (struct elf32_phdr *)(elf_data + ehdr->e_phoff);

	for (i = 0; i < ehdr->e_phnum; i++, phdr++) {
		u32 da = phdr->p_paddr;
		u32 memsz = phdr->p_memsz;
		u32 filesz = phdr->p_filesz;
		u32 offset = phdr->p_offset;
		bool is_iram;
		void __iomem *va;

		if (phdr->p_type != PT_LOAD || !filesz)
			continue;

		if (filesz > memsz) {
			dev_err(dev, "bad phdr filesz 0x%x memsz 0x%x\n", filesz, memsz);
			return -EINVAL;
		}

		if (offset + filesz > fw->size) {
			dev_err(dev, "truncated fw: need 0x%x avail 0x%zx\n",
					offset + filesz, fw->size);
			return -EINVAL;
		}

		is_iram = (phdr->p_flags & PF_X) != 0;
		if (is_iram) {
			if (da + memsz > TI_PRU_IRAM_SIZE) {
				dev_err(dev, "IRAM segment overflow: da 0x%x memsz 0x%x\n", da, memsz);
				return -EINVAL;
			}
			va = pru->iram + da;
		} else {
			if (da + memsz > TI_PRU_DRAM_SIZE) {
				dev_err(dev, "DRAM segment overflow: da 0x%x memsz 0x%x\n", da, memsz);
				return -EINVAL;
			}
			va = pru->dram + da;
		}

		memcpy_toio(va, elf_data + offset, filesz);
		if (memsz > filesz)
			memset_io(va + filesz, 0, memsz - filesz);
	}

	return ret;
}

static int ti_pru_rproc_parse_fw(struct rproc *rproc, const struct firmware *fw)
{
	int ret;
	int i;
	struct resource_table *table;

	ret = rproc_elf_load_rsc_table(rproc, fw);
	if (ret)
		return ret;

	table = rproc->cached_table;
	if (table) {
		for (i = 0; i < table->num; i++) {
			struct fw_rsc_hdr *hdr = (void *)table + table->offset[i];

			if (hdr->type == RSC_VDEV) {
				struct fw_rsc_vdev *vdev = (void *)hdr + sizeof(*hdr);
				int v;

				for (v = 0; v < vdev->num_of_vrings; v++) {
					if (vdev->vring[v].da == 0)
						vdev->vring[v].da = FW_RSC_ADDR_ANY;
				}
			}
		}
	}

	return 0;
}

static const struct rproc_ops ti_pru_rproc_ops = {
	.start = ti_pru_rproc_start,
	.stop = ti_pru_rproc_stop,
	.kick = ti_pru_rproc_kick,
	.da_to_va = ti_pru_rproc_da_to_va,
	.load = ti_pru_rproc_load_elf_segments,
	.parse_fw = ti_pru_rproc_parse_fw,
	.find_loaded_rsc_table = rproc_elf_find_loaded_rsc_table,
	.get_boot_addr = rproc_elf_get_boot_addr,
};

static const struct regmap_config ti_pru_ctrl_regmap_config = {
	.name = "ctrl",
	.reg_bits = 32,
	.val_bits = 32,
	.reg_stride = 4,
	.max_register = 0x2c,
};

static const struct of_device_id ti_pru_rproc_of_match[] = {
	{.compatible = "ev3dev,da850-pru-rproc",},
	{},
};

MODULE_DEVICE_TABLE(of, ti_pru_rproc_of_match);

static irqreturn_t ti_pru_vq_irq_thread(int irq, void *p)
{
	struct rproc *rproc = p;

	rproc_vq_interrupt(rproc, 0);
	rproc_vq_interrupt(rproc, 1);

	return IRQ_HANDLED;
}

static int ti_pru_rproc_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	const char *name, *firmware = NULL;
	struct rproc *rproc;
	struct ti_pru_data *pru;
	void __iomem *ctrl;
	int err;

	name = dev->of_node ? dev->of_node->name : dev_name(dev);
	device_property_read_string(dev, "firmware", &firmware);

	rproc = devm_rproc_alloc(dev, name, &ti_pru_rproc_ops, firmware, sizeof(*pru));
	if (!rproc)
		return -ENOMEM;

	platform_set_drvdata(pdev, rproc);

	/* auto boot only if device tree specified firmware file */
	rproc->auto_boot = firmware != NULL;

	pru = rproc->priv;

	pru->dram = devm_platform_ioremap_resource_byname(pdev, "dram");
	if (IS_ERR(pru->dram))
		return PTR_ERR(pru->dram);

	ctrl = devm_platform_ioremap_resource_byname(pdev, "ctrl");
	if (IS_ERR(ctrl))
		return PTR_ERR(ctrl);

	pru->ctrl = devm_regmap_init_mmio(dev, ctrl,
									&ti_pru_ctrl_regmap_config);
	if (IS_ERR(pru->ctrl))
		return PTR_ERR(pru->ctrl);

	pru->iram = devm_platform_ioremap_resource_byname(pdev, "iram");
	if (IS_ERR(pru->iram))
		return PTR_ERR(pru->iram);

	pru->vq_to_pru_irq = platform_get_irq_byname(pdev, "vq-to-pru");
	if (pru->vq_to_pru_irq < 0) {
		dev_err(dev, "failed to get vq-to-pru IRQ\n");
		return pru->vq_to_pru_irq;
	}

	/* no_action should never be called since this IRQ is routed to PRU */
	err = devm_request_irq(dev, pru->vq_to_pru_irq, no_action, 0,
						name, rproc);
	if (err < 0) {
		dev_err(dev, "failed to request vq-to-pru IRQ\n");
		return err;
	}

	pru->vq_from_pru_irq = platform_get_irq_byname(pdev, "vq-from-pru");
	if (pru->vq_from_pru_irq < 0) {
		dev_err(dev, "failed to get vq-from-pru IRQ\n");
		return pru->vq_from_pru_irq;
	}

	err = devm_request_threaded_irq(dev, pru->vq_from_pru_irq, NULL,
									ti_pru_vq_irq_thread, IRQF_ONESHOT,
									name, rproc);
	if (err < 0) {
		dev_err(dev, "failed to request vq-from-pru IRQ\n");
		return err;
	}

	return rproc_add(rproc);
}

static void ti_pru_rproc_remove(struct platform_device *pdev)
{
	struct rproc *rproc = platform_get_drvdata(pdev);

	rproc_del(rproc);
}

static struct platform_driver ti_pru_rproc_driver = {
	.probe = ti_pru_rproc_probe,
	.remove = ti_pru_rproc_remove,
	.driver = {
		.name = "ti-pru-rproc",
		.of_match_table = ti_pru_rproc_of_match,
	},
};

module_platform_driver(ti_pru_rproc_driver);

MODULE_AUTHOR("David Lechner <david@lechnology.com>");

MODULE_LICENSE("GPL v2");

MODULE_DESCRIPTION("Remoteproc driver for TI PRU");
