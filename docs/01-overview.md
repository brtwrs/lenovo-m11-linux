# 1. Overview and requirements

**Device:** Lenovo Tab M11, **TB330FU** (wifi). Tested firmware: Android 13,
`TB330FU_ROW_OPEN_USER_V14.218_T_ZUI_15.1.018_ST_231020` (vendor partition: Android 12).
SoC MediaTek Helio G88 (platform `mt6768`), Mali-G52 MC2, 4 GB RAM, 1200×1920 90 Hz panel with a Himax in-cell
(TDDI) touchscreen on SPI, kernel 4.19 (A/B, slot `_a`, dynamic partitions; the ramdisk lives in `boot_a`, header
v2; `init_boot` and `vendor_boot` are empty).

**What you get:** Debian 12 arm64 in a chroot on `/data/linux`, started very early in boot by a Magisk module, with
Sway on the GPU and your own app on top. Android keeps its kernel, init and vendor services; only its UI is stopped.
You can still boot Android (Volume UP during boot).

**Why not mainline / postmarketOS?** The wifi is MediaTek's connsys (`wlan_drv_gen4m`), which has no mainline
driver, and the touchscreen is a Himax TDDI part on SPI. A mainline kernel would give you at most a screen without
touch or wifi. So, like the M7 and M8 projects, everything goes through Android's own drivers.

**You need:**
- A Linux or macOS machine with `adb`, `fastboot`, Python 3 and [mtkclient](https://github.com/bkerler/mtkclient).
  The BROM steps worked from a Mac with a direct USB port; through USB passthrough into a container the handshake
  failed.
- Magisk (tested 31.1); its arm64 tools for patching `boot_a` on the tablet.
- The Android NDK (r27c tested) for the Android-side helpers and the `libladder.so` stub.
- Halium system images from LuneOS (arm64 Halium 13 and Halium 11) for bionic and the hwcomposer compat layer.
- A Debian 12 arm64 rootfs. If you already run the M8 setup, its rootfs works on the M11 as is (chapter 3).

**Time:** a day if everything goes right.
