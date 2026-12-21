#
# Copyright (C) 2026 HiHope Open Source Organization .
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.
#

BATTERY_DIR := $(dir $(realpath $(lastword $(MAKEFILE_LIST))))
BATTERY_MODEL := $(abspath $(BATTERY_DIR)/../../../../../framework/model/battery)
# Keep object paths relative, as in the existing KHDF sensor chipset build.
BATTERY_MODEL_OBJ := ../../../../../../hdf_core/framework/model/battery

ifeq ($(CONFIG_DRIVERS_HDF_BATTERY),y)
obj-y += $(BATTERY_MODEL_OBJ)/adapter/linux/battery_platform.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_device_manager.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_scheduler.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_event.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_adaptive_policy.o
obj-y += $(BATTERY_MODEL_OBJ)/src/hdf_battery_manager.o
obj-y += $(BATTERY_MODEL_OBJ)/src/hdf_battery_service.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_profile.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_estimator.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_charge_controller.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_charge_policy.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_standard_policy.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_expansion.o
obj-y += $(BATTERY_MODEL_OBJ)/src/battery_management_config.o
obj-y += $(BATTERY_MODEL_OBJ)/config/battery_config_parser.o

obj-$(CONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU) += $(BATTERY_MODEL_OBJ)/driver/fuelgauge/ump9620_fgu_hdf.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU) += $(BATTERY_MODEL_OBJ)/driver/fuelgauge/ump9620_fgu_config.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_UMP9620_FGU) += $(BATTERY_MODEL_OBJ)/adapter/linux/ump9620_fgu_platform.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += $(BATTERY_MODEL_OBJ)/driver/charger/sc8960x-charger/sc8960x_core.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += $(BATTERY_MODEL_OBJ)/driver/charger/sc8960x-charger/sc8960x_config.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += $(BATTERY_MODEL_OBJ)/adapter/linux/sc8960x_watchdog.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += $(BATTERY_MODEL_OBJ)/adapter/linux/sc8960x_pmic.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += $(BATTERY_MODEL_OBJ)/driver/charger/sc8960x-charger/sc8960x_hdf.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += $(BATTERY_MODEL_OBJ)/adapter/linux/sc8960x_psy.o
ccflags-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += -I$(BATTERY_MODEL)/driver/charger/sc8960x-charger
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X_VBUS) += $(BATTERY_MODEL_OBJ)/adapter/linux/sc8960x_vbus_regulator.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_PSY_SOURCE) += $(BATTERY_MODEL_OBJ)/adapter/linux/battery_psy_source.o
obj-$(CONFIG_DRIVERS_HDF_BATTERY_PSY) += $(BATTERY_MODEL_OBJ)/adapter/linux/battery_power_supply.o

ifeq ($(CONFIG_EXTCON)$(CONFIG_OF),yy)
obj-$(CONFIG_DRIVERS_HDF_BATTERY_SC8960X) += $(BATTERY_MODEL_OBJ)/adapter/linux/sc8960x_typec.o
CFLAGS_$(BATTERY_MODEL_OBJ)/driver/charger/sc8960x-charger/sc8960x_hdf.o += -DSC8960X_TYPEC_EXTCON
CFLAGS_$(BATTERY_MODEL_OBJ)/adapter/linux/sc8960x_typec.o += -I$(srctree)/drivers/hdf/framework/include/utils
endif

ccflags-y += -I$(BATTERY_MODEL)/include \
    -I$(srctree)/drivers/hdf/framework/include/platform \
    -I$(srctree)/drivers/hdf/framework/core/common/include/host \
    -I$(srctree)/drivers/hdf/framework/core/host/include \
    -I$(srctree)/drivers/hdf/framework/core/shared/include \
    -I$(srctree)/drivers/hdf/framework/utils/include \
    -I$(srctree)/drivers/hdf/inner_api/osal/shared \
    -I$(srctree)/drivers/hdf/inner_api/utils \
    -I$(srctree)/drivers/hdf/inner_api/core \
    -I$(srctree)/drivers/hdf/inner_api/host/shared \
    -I$(srctree)/drivers/hdf/khdf/osal/include \
    -I$(srctree)/bounds_checking_function/include
endif # CONFIG_DRIVERS_HDF_BATTERY
