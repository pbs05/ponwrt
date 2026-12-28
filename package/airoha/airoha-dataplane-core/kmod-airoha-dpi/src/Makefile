# SPDX-License-Identifier: GPL-2.0-only
obj-m += airoha_dpi.o
airoha_dpi-y := dpi_main.o dpi_parse.o dpi_proc.o dpi_npu.o
ccflags-y += -Wall
ifneq ($(wildcard $(src)/../../../airoha-soc-specs/include),)
ccflags-y += -I$(src)/../../../airoha-soc-specs/include
endif
ifneq ($(wildcard $(src)/../../include/kshim),)
ccflags-y += -I$(src)/../../include/kshim
endif
ifneq ($(wildcard $(src)/include/airoha-soc),)
ccflags-y += -I$(src)/include/airoha-soc
endif
ifneq ($(wildcard $(src)/include/kshim),)
ccflags-y += -I$(src)/include/kshim
endif
