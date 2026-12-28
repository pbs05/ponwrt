# SPDX-License-Identifier: GPL-2.0-only
obj-m := airoha_ifc_qos.o
ifneq ($(wildcard $(src)/../../../airoha-soc-specs/include),)
ccflags-y += -I$(src)/../../../airoha-soc-specs/include
endif
ifneq ($(wildcard $(src)/../../include),)
ccflags-y += -I$(src)/../../include/kshim
ccflags-y += -I$(src)/../../include
endif

# OpenWrt packages copy the shared headers into $(PKG_BUILD_DIR)/include.
ifneq ($(wildcard $(src)/include/airoha-soc),)
ccflags-y += -I$(src)/include/airoha-soc
endif
ifneq ($(wildcard $(src)/include/kshim),)
ccflags-y += -I$(src)/include/kshim
endif
ifneq ($(wildcard $(src)/include/dp),)
ccflags-y += -I$(src)/include/dp
endif
