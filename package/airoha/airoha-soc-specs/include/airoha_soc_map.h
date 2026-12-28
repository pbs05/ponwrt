/* SPDX-License-Identifier: GPL-2.0-only OR MIT */
/*
 * Clean-room physical memory map, GICv3 SPI lines, and PSE port matrix
 * for Airoha AN7581 (EN7581), AN7583, and AN7552 (EN7552) SoCs.
 */
#ifndef AIROHA_SOC_MAP_H
#define AIROHA_SOC_MAP_H

#include <stdint.h>

/* 1. Core SoC MMIO Physical Base Addresses */
#define AIROHA_GICV3_PHYS_BASE          0x09000000UL
#define AIROHA_GICV3_ITS_PHYS_BASE      0x09020000UL

/* RISC-V 32-bit Multi-Hart NPU Subsystem */
#define AIROHA_NPU_L2_SRAM_BASE         0x1e800000UL /* 384KB..512KB I/D L2 SRAM (ARM view) */
#define AIROHA_NPU_L2_SRAM_SIZE_7552    0x00060000UL
#define AIROHA_NPU_L2_SRAM_SIZE_7581    0x00078000UL /* 480 KiB on AN7581 */
#define AIROHA_NPU_L2_SRAM_SIZE_7583    0x00080000UL
#define AIROHA_NPU_SHARED_SRAM_BASE     0x1e900000UL /* Data SRAM (ARM view: 32KB AN7581, 64KB AN7583) */
#define AIROHA_NPU_SHARED_SRAM_SIZE     0x00010000UL
#define AIROHA_NPU_SHARED_SRAM_SIZE_7581 0x00008000UL
/* NPU RV32 bus aliases (bit 29 set for SRAM, 0x40000000 for uncached DRAM) */
#define AIROHA_NPU_L2C_SRAM_BASE        0x1e880000UL /* 256 KiB L2C-as-SRAM (ARM view, AN7581) */
#define AIROHA_NPU_L2C_SRAM_SIZE        0x00040000UL
#define AIROHA_NPU_RV32_SRAM_BASE       0x3e800000UL
#define AIROHA_NPU_RV32_L2C_SRAM_BASE   0x3e880000UL
#define AIROHA_NPU_RV32_SHARED_BASE     0x3e900000UL
#define AIROHA_NPU_RV32_DRAM_UNCACHED   0x40000000UL
#define AIROHA_NPU_RV32_DRAM_CACHED     0x80000000UL

#define AIROHA_NPU_BUS_RST_REG          0x1ec00f00UL /* NPU internal bus soft release */
#define AIROHA_NPU_HW_MUTEX_BASE        0x1ec03000UL /* 32 HW mutexes (status +0x000, lock +0x180, unlock +0x200) */
#define AIROHA_NPU_DBG_BASE             0x1ec05000UL /* NPUv2 PC/SP/LR debug window */
#define AIROHA_NPU_CLUSTER_BASE         0x1ec06000UL /* NPUv2 multi-hart boot controller */
#define AIROHA_NPU_MBOX_BASE            0x1ec0c000UL /* MBQ0..8 + MIB0..31 */
#define AIROHA_NPU_HOSTADPT_BASE        0x1ec0d000UL /* Host Adapter DMA rings */
#define AIROHA_NPU_RBUS_BASE            0x1ec0e000UL
#define AIROHA_NPU_L2C_CTRL_REG         0x1ec0f200UL /* Write 1 to map 256 KiB L2C as SRAM at 0x3e880000 */
#define AIROHA_NPU_UART_BASE            0x1ec10000UL
#define AIROHA_NPU_TIMER0_BASE          0x1ec10100UL /* Per-hart timers & WDT */
#define AIROHA_NPU_TIMER1_BASE          0x1ec10200UL
#define AIROHA_NPU_SCU_BASE             0x1ec11000UL /* Per-hart clock & SRAM power gating */
#define AIROHA_NPU_SUBSYS_RST_REG       0x1ec11834UL /* NPU sub-block reset pulse register */
#define AIROHA_NPU_BRIDGE_BASE          0x1ec12000UL /* Zero-copy NPU Bridge (8ch AN7581 / 4ch AN7583 / 2ch AN7552) */

/* Bus, Flash, SerDes, SCU */
#define AIROHA_RBUS_BASE                0x1fa00000UL
#define AIROHA_HSDMA_BASE               0x1fa01800UL
#define AIROHA_SNFI_SPI_CTRL_BASE       0x1fa10000UL
#define AIROHA_SNFI_SPI2NFI_BASE        0x1fa11000UL
#define AIROHA_SNFI_SPI_ECC_BASE        0x1fa12000UL
#define AIROHA_CHIP_SCU_BASE            0x1fa20000UL
#define AIROHA_CHIP_SCU_PON_I2C_MODE    0x015cUL     /* Bit 21: PON pad mux (pins 17..20) */
#define AIROHA_CHIP_SCU_NPU_PLL_REG     0x01fcUL     /* NPU PLL clock selector and divider */
#define AIROHA_RBUS_SRAM_BASE           0x1fa40000UL
#define AIROHA_SLM_BASE                 0x1fa60000UL /* Share Link Manager */
#define AIROHA_ETH_USXGMII_PCS_BASE     0x1fa70000UL
#define AIROHA_XPON_USXGMII_PCS_BASE    0x1fa80000UL
#define AIROHA_TRNG_BASE                0x1faa1000UL
#define AIROHA_PON_PHY_BASE             0x1faf0000UL /* Valid CSR allowlist: +0x100..+0x5ff & 10G ext */

#define AIROHA_SCU_BASE                 0x1fb00000UL
#define AIROHA_SCU_SYS_RST_REG          0x0040UL     /* NEVER write the whitelist system-reset value from NPU FW */
#define AIROHA_SCU_STEPPING_REG         0x005cUL     /* 0x1 = Pre-E2 stepping */
#define AIROHA_SCU_CHIP_ID_REG          0x0064UL     /* fam = val >> 16 */
#define AIROHA_SCU_WAN_CONF_REG         0x0070UL     /* WAN MAC mux selector */
#define AIROHA_SCU_DYING_GASP_REG       0x0084UL
#define AIROHA_SCU_VARIANT_REG          0x0284UL     /* rev = ((val >> 3) & 0x10) | (val & 0xF) */
#define AIROHA_SCU_RST_CTRL0_REG        0x0830UL
#define AIROHA_SCU_RST_CTRL1_REG        0x0834UL     /* FE / PON soft reset bits */

/* General DMA (GDMA) memory copy engine (16B stride per channel, +0x204 done W1C) */
#define AIROHA_GDMA_BASE                0x1fb30000UL
#define AIROHA_GDMA_DONE_STS_REG        0x1fb30204UL

/* Frame Engine (FE / PSE), IFC, TDMA, Dual-PPE, Dual-QDMA, GSW */
#define AIROHA_FE_BASE                  0x1fb50000UL
#define AIROHA_FE_IFC_BASE              0x1fb50200UL /* 64-TCAM + Dual-LUT Classifier */
#define AIROHA_FE_VIP_BASE              0x1fb50300UL /* 32-slot VIP packet bypass */
#define AIROHA_FE_GDM1_BASE             0x1fb50500UL /* Internal MT7530 switch MAC */
#define AIROHA_FE_TDMA_TX_BASE          0x1fb50800UL /* FE TDMA TX rings (WFO RX -> PPE) */
#define AIROHA_FE_TDMA_RX_BASE          0x1fb50900UL /* FE TDMA RX rings (PPE -> WFO TX) */
#define AIROHA_FE_TDMA_GLB_CFG          0x1fb50a04UL
#define AIROHA_FE_TDMA_INT_STS          0x1fb50a20UL
#define AIROHA_FE_TDMA_INT_MASK         0x1fb50a28UL
#define AIROHA_FE_TDMA_DELAY_INT        0x1fb50a2cUL
#define AIROHA_FE_PPE1_BASE             0x1fb50c00UL /* Primary PPE1 */
#define AIROHA_FE_PPE1_SRAM_CTRL        0x1fb50f1cUL /* PPE1 indirect SRAM FOE commit */
#define AIROHA_FE_PPE1_SRAM_DATA        0x1fb50f20UL /* PPE1 80B (20x32b) indirect FOE entry */
#define AIROHA_FE_TDMA_TXDONE_INFO      0x1fb50fdcUL /* PPE-miss FOE[15:0] | CRSN[20:16] */
#define AIROHA_FE_TDMA_TXDONE_FIFO      0x1fb50fe0UL /* bit31=empty, bit16=fast_free, [15:0]=buf_id, W bit30=pop */
#define AIROHA_FE_TDMA_TXDONE_CNT       0x1fb50fe4UL /* [15:0] hardware completion count */
#define AIROHA_FE_TDMA_TXDONE_CFG       0x1fb50fe8UL /* TX-Done FIFO watermark/config */
#define AIROHA_FE_GDM2_BASE             0x1fb51500UL /* xPON WAN MAC port */
#define AIROHA_FE_PPE2_BASE             0x1fb51c00UL /* Secondary PPE2 (AN7581 dual-PPE) */
#define AIROHA_FE_PPE2_SRAM_CTRL        0x1fb51f1cUL /* PPE2 indirect SRAM FOE commit */
#define AIROHA_FE_PPE2_SRAM_DATA        0x1fb51f20UL /* PPE2 80B (20x32b) indirect FOE entry */
#define AIROHA_FE_AC_MIB_BASE           0x1fb52000UL /* Per-group 64-bit flow accounting */
#define AIROHA_FE_CDM4_TXDONE_ROUTE     0x1fb521f0UL /* CDM4 -> TDMA TX-Done routing */
#define AIROHA_FE_CDM4_TXDONE_EN        0x1fb52230UL /* CDM4 -> TDMA TX-Done FIFO enable */
#define AIROHA_FE_GDM4_BASE             0x1fb52500UL /* 2nd external 10G/2.5G MAC (AN7581) */

#define AIROHA_QDMA0_LAN_BASE           0x1fb54000UL /* LAN QDMA (0x2000 window) */
#define AIROHA_QDMA0_WDMA_RX_EN         0x1fb54710UL /* Bit 31 enables PPE WDMA -> TDMA RX */
#define AIROHA_QDMA0_TXQ_DEPTH_BASE     0x1fb55100UL /* Live QDMA0 queue depth registers (+0x1100/04) */
#define AIROHA_QDMA1_WAN_BASE           0x1fb56000UL /* WAN/PON QDMA on AN7581/AN7583 */
#define AIROHA_QDMA1_TXQ_DEPTH_BASE     0x1fb57100UL /* Live QDMA1 queue depth registers (+0x1100/04) */
#define AIROHA_GSW_MT7530_BASE          0x1fb58000UL /* Embedded Gigabit Switch */
#define AIROHA_PTP_1588_BASE            0x1fb5e000UL

/* 10G xPON MAC, Crypto, Native FTTR OLT, Peripherals */
#define AIROHA_XPON_TOP_BASE            0x1fb60000UL
#define AIROHA_GPON_MAC_BASE            0x1fb64000UL /* +0x4000 */
#define AIROHA_XGPON_MAC_BASE           0x1fb65000UL /* +0x5000 (XG-PON / XGS-PON) */
#define AIROHA_EPON_MAC_BASE            0x1fb66000UL /* +0x6000 (EPON / 10G-EPON) */

#define AIROHA_EIP93_CRYPTO_BASE        0x1fb70000UL /* Inside Secure EIP-93 engine */
#define AIROHA_PCM_VOIP_BASE            0x1fbd0000UL
#define AIROHA_TOD_BASE                 0x1fbe2300UL
#define AIROHA_FTTR_OLT_MAC_BASE        0x1fbe4000UL /* AN7583 on-die FTTR OLT MAC */
#define AIROHA_FTTR_OLT_PHY_BASE        0x1fbe5000UL /* AN7583 on-die FTTR OLT PHY */
#define AIROHA_UART0_BASE               0x1fbf0000UL
#define AIROHA_SIF_I2C0_BASE            0x1fbf8000UL /* Optical BOSA I2C master (0x50/0x51) */
#define AIROHA_IPSEC_WRAP_BASE          0x1fbfa000UL

/* 2. GICv3 SPI Interrupt Numbers */
#define AIROHA_SPI_IRQ_TIMER1           20
#define AIROHA_SPI_IRQ_PCM              27
#define AIROHA_SPI_IRQ_PTP_1588         31
#define AIROHA_SPI_IRQ_UART2            32
#define AIROHA_SPI_IRQ_XHCI0            33
#define AIROHA_SPI_IRQ_TRNG             35
#define AIROHA_SPI_IRQ_FE_PSE           37
#define AIROHA_SPI_IRQ_PCIE0            39
#define AIROHA_SPI_IRQ_PCIE1            40
#define AIROHA_SPI_IRQ_PCIE2            41
#define AIROHA_SPI_IRQ_XPON_MAC         42
#define AIROHA_SPI_IRQ_PON_PHY          43
#define AIROHA_SPI_IRQ_SCU              47
#define AIROHA_SPI_IRQ_SNFI_SPI         51
#define AIROHA_SPI_IRQ_HSDMA            63
#define AIROHA_SPI_IRQ_ETH_USXGMII      66
#define AIROHA_SPI_IRQ_TOD              78
#define AIROHA_SPI_IRQ_IPSEC            79
#define AIROHA_SPI_IRQ_NPU_MBOX2HOST    118
#define AIROHA_SPI_IRQ_XHCI1            150
#define AIROHA_SPI_IRQ_FTTR_OLT_PHY     215
#define AIROHA_SPI_IRQ_FTTR_OLT_MAC     216

/* 3. PSE Force-Port IDs (iblk2.fpidx) */
enum airoha_pse_port {
    AIROHA_FP_PDMA       = 0,  /* CDM1 -> CPU QDMA0 slow-path RX */
    AIROHA_FP_GDMA1      = 1,  /* MT7530 LAN switch (fqos=1 routes via QDMA0 HW_FWD) */
    AIROHA_FP_GDMA2      = 2,  /* xPON WAN MAC (fqos=1 routes via QDMA1 HW_FWD) */
    AIROHA_FP_GDMA3      = 3,  /* High-speed SerDes 1 (2.5G/10G LAN/WAN + HW Arbiter) */
    AIROHA_FP_PPE1       = 4,  /* Primary PPE1 */
    AIROHA_FP_QDMA_SW    = 5,  /* QDMA software ring */
    AIROHA_FP_NPU        = 6,  /* Direct packet pipe to RISC-V NPU harts */
    AIROHA_FP_WDMA       = 7,  /* Wi-Fi WDMA / TDMA offload engine (OQ10/OQ11) */
    AIROHA_FP_PPE2       = 8,  /* Secondary PPE2 (AN7581) */
    AIROHA_FP_GDMA4      = 9,  /* High-speed SerDes 2 (AN7581 2nd 10G/2.5G port) */
    AIROHA_FP_QDMA_MCAST = 14, /* Hardware 1-to-N multicast replicator (fqos=1) */
    AIROHA_FP_DROP       = 15, /* Silent hardware drop (must clear bfib1.ttl=0) */
};

#endif /* AIROHA_SOC_MAP_H */
