LOCAL_PATH := $(call my-dir)

PRODUCT_PACKAGES += \
    android.hardware.graphics.allocator@2.0-impl \
    android.hardware.graphics.allocator@2.0-service \
    android.hardware.graphics.mapper@2.0-impl-2.1 \
    android.hardware.graphics.composer@2.2-impl \
    android.hardware.graphics.composer@2.2-service \
    gralloc.cupid \
    hwcomposer.cupid \
    android.hardware.audio@2.0-service \
    android.hardware.audio@5.0-impl \
    android.hardware.audio.effect@5.0-impl \
    audio.primary.cupid \
    android.hardware.memtrack@1.0-impl \
    android.hardware.memtrack@1.0-service \
    memtrack.cupid \
    libion

# Use the Android 10 H616 policy generation while the RGSP mixer paths are
# narrowed to its internal audiocodec, card 0/device 0.
PRODUCT_COPY_FILES += \
    device/softwinner/cupid-common/configs/audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_configuration.xml \
    device/softwinner/cupid-common/configs/audio_platform_info.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_platform_info.xml \
    device/softwinner/cupid-common/configs/audio_effects.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_effects.xml \
    device/softwinner/cupid-common/configs/audio_policy_volumes_drc.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_policy_volumes_drc.xml \
    device/softwinner/cupid-common/configs/usb_audio_policy_configuration.xml:$(TARGET_COPY_OUT_VENDOR)/etc/usb_audio_policy_configuration.xml

# Select at the source: inherited PRODUCT_COPY_FILES entries are expanded later.
ifeq ($(TARGET_PRODUCT),h700_rgsp)
PRODUCT_COPY_FILES += \
    device/roc/rgsp/configs/audio_mixer_paths.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_mixer_paths.xml
else
PRODUCT_COPY_FILES += \
    device/softwinner/cupid-perf1/configs/audio_mixer_paths.xml:$(TARGET_COPY_OUT_VENDOR)/etc/audio_mixer_paths.xml
endif

PRODUCT_SYSTEM_DEFAULT_PROPERTIES += \
    ro.config.low_ram=true \
    ro.lmk.use_psi=true \
    ro.config.per_app_memcg=false \
    ro.kernel.android.checkjni=0

# Booting by charger while off: U-Boot continues with androidboot.mode=charger
# and init starts only the charger class (no Zygote, no bootanim), so healthd
# (/charger) owns the screen. Its animation lives in root filesystem resources
# resolved by minui relative to /res/images (bootable/recovery/minui/
# resources.cpp). Without these files nothing repaints the screen and the boot
# ramdisk's "loading" frame stays on forever (issue #1). charger_res_images is
# AOSP healthd's own module for exactly this path (system/core/healthd/
# Android.mk); do NOT also PRODUCT_COPY_FILES the same PNGs - the module's
# install rule already defines those targets and the build fails with
# "overriding commands". charger.te grants r_dir_file(charger, rootfs); the
# candidate sepolicy labels the files rootfs.
PRODUCT_PACKAGES += \
    charger_res_images

# healthd's own minui graphics never come up on H700 charger boots (input and
# battery loops run, fb0 is never opened), so roc-charge-screen draws the
# battery frame into the framebuffer from the same rootfs resources; init
# starts it through the restored vendor hw rc (see init.sun50iw9p1.rc).
PRODUCT_COPY_FILES += \
    device/roc/h700-common/charger/roc-charge-screen.sh:system/bin/roc-charge-screen.sh \
    device/roc/h700-common/charger/init.sun50iw9p1.rc:$(TARGET_COPY_OUT_VENDOR)/etc/init/hw/init.sun50iw9p1.rc \
    device/roc/h700-common/charger/charge_0.raw.gz:root/res/images/charger/charge_0.raw.gz \
    device/roc/h700-common/charger/charge_1.raw.gz:root/res/images/charger/charge_1.raw.gz \
    device/roc/h700-common/charger/charge_2.raw.gz:root/res/images/charger/charge_2.raw.gz \
    device/roc/h700-common/charger/charge_3.raw.gz:root/res/images/charger/charge_3.raw.gz \
    device/roc/h700-common/charger/charge_4.raw.gz:root/res/images/charger/charge_4.raw.gz \
    device/roc/h700-common/charger/charge_5.raw.gz:root/res/images/charger/charge_5.raw.gz

# Native charge screen painter (issue #1, 2026-12-06): the 12-05 release
# shipped a fully-granted enforcing policy (verified inside the published
# system/vendor images), yet the screen stayed on the ramdisk loading frame,
# so the script's remaining dynamic steps (kernel shebang interpreter load in
# the charger domain, four toybox fork/execs, rootfs frame reads) stay
# unproven on device. This binary renders the same byte-identical frames
# with plain fb0/sysfs/kmsg syscalls and reuses the one exec path proven live
# on device: init -> seclabel u:r:charger:s0 (vendor.charger). It needs no
# policy beyond what roc_charger_screen.te already grants (its linker/libc
# reads are stock `domain` grants, exercised by vendor.charger on device).
PRODUCT_PACKAGES += \
    roc_charge_screen

# In charger mode holding the power key ~2s continues a full boot in place
# (sys.boot_from_charger_mode=1 -> init.rc "trigger late-init"). Without this
# property healthd falls back to reboot(RB_AUTOBOOT); a warm reboot keeps the
# PMIC boot source "charger", so the device would return to the charge path
# instead of booting. Unplugging still powers off after 10s (healthd
# UNPLUGGED_SHUTDOWN_TIME); the screen blanks after the 3 animation cycles.
PRODUCT_SYSTEM_DEFAULT_PROPERTIES += \
    ro.enable_boot_charger_mode=true

PRODUCT_PROPERTY_OVERRIDES += \
    ro.opengles.version=196610 \
    ro.sf.lcd_density=213 \
    vendor.audio.output.active=AUDIO_CODEC \
    vendor.audio.input.active=AUDIO_CODEC
