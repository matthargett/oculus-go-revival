# SPDX-License-Identifier: BSD-3-Clause
# Private development images only. No permissions, native library exports or
# feature declarations are installed by default.
ifeq ($(PACIFIC_OPENXR_LAB),true)
_pacific_xr_config := $(call my-dir)
# Requires the product to provide a 64-bit shared library module at
# /system/lib64/libpacificxr.so and a suitable classloader namespace policy.
PRODUCT_PACKAGES += libpacificxr
PRODUCT_COPY_FILES += \
    $(_pacific_xr_config)/active_runtime.aarch64.json:$(TARGET_COPY_OUT_SYSTEM)/etc/openxr/1/active_runtime.aarch64.json
ifeq ($(PACIFIC_OPENXR_LAB_FEATURE),true)
PRODUCT_COPY_FILES += \
    $(_pacific_xr_config)/android.software.xr.api.openxr.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.software.xr.api.openxr.xml
endif
# The March 2024 Sailfish guest already contains CompanionDeviceManager.
# This independent switch allows testing the binder services before XR UI.
ifeq ($(PACIFIC_OPENXR_LAB_COMPANION),true)
PRODUCT_COPY_FILES += \
    $(_pacific_xr_config)/android.software.companion_device_setup.xml:$(TARGET_COPY_OUT_SYSTEM)/etc/permissions/android.software.companion_device_setup.xml
endif
endif
