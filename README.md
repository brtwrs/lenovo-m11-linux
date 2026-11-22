# Debian on the Lenovo Tab M11 (TB330FU), with the GPU

Run a real Debian 12 (arm64) on the Lenovo Tab M11 (TB330FU, MediaTek Helio G88 / `mt6768`, Mali-G52 MC2,
4 GB RAM, Android 13), with wifi, touch, a **GPU-accelerated Wayland compositor (Sway) at 90 Hz**, sound,
microphone, cameras and sensors, so it can drive a smooth wall dashboard without the Android UI.

This is the third tablet in the series, after [lenovo-m7-linux](https://github.com/brtwrs/lenovo-m7-linux) and
[lenovo-m8-linux](https://github.com/brtwrs/lenovo-m8-linux). It is not a mainline port: the stock Lenovo kernel (4.19)
and Android's vendor services keep running, and Debian runs next to them in a chroot that takes over the screen.
The GPU goes through [libhybris](https://github.com/libhybris/libhybris) and Android's own hwcomposer, the way
Halium/Droidian phones do it. Camera, sound and sensors stay Android things too: small NDK helpers on the Android
side hand them over to Linux.

Most of the setup is **identical to the M8**, and the M8 repo's rootfs runs on the M11 unchanged. This repo
contains the full setup plus the four things the M11 needs on top (Android 13 instead of 12, Mali instead of
PowerVR, a Himax in-cell touchscreen):

1. **Unlock without Lenovo's unlock file**: `fastboot flashing unlock` is refused ("Sn Image Auth fail"), but
   mtkclient can unlock `seccfg` from BROM, and the tablet keeps its data ([chapter 2](docs/02-unlock-and-root.md)).
2. **A stub `libladder.so`**: the MTK hwcomposer's software watchdog unwinds stacks with Android 13's
   libunwindstack, which crashes (SIGBUS) under Halium's bionic ([chapter 5](docs/05-gpu-libhybris.md)).
3. **A fence leak**, one fd per frame, in Halium's hwc2 compat layer and in wlroots' hwcomposer backend; without the
   fixes Sway stops accepting clients after ten seconds ([chapter 6](docs/06-sway.md)).
4. **Two more system_server stand-ins** for Android 13's camera service ([chapter 7](docs/07-camera-sound-sensors.md)).

> ⚠️ **Read [docs/02-unlock-and-root.md](docs/02-unlock-and-root.md) first.** Make the BROM backup before you change
> anything. You do this at your own risk.

## What works

| | Status | Notes |
|---|---|---|
| Screen, backlight | ✅ | 1200×1920 at 90 Hz through Android's hwcomposer; backlight 0 is really black |
| **GPU** (Mali-G52 MC2, GLES 3.2) | ✅ | libhybris (Halium 13 bionic + Halium 11 hwcomposer compat) + Droidian wlroots + **Sway 1.6.1**; Qt Quick at 90 fps |
| Touch | ✅ | `himax-touchscreen` (Himax TDDI, SPI) through libinput; tracking IDs only, no `BTN_TOUCH` |
| Wifi | ✅ | MediaTek connsys via `/dev/wmtWifi`, Debian's `wpa_supplicant` |
| Battery, charging, thermal | ✅ | `/sys/class/power_supply/battery` |
| Buttons (Power, Vol+, Vol−) | ✅ | all on `mtk-kpd` |
| Screen standby, tap to wake | ✅ | backlight 0 + black screen; `dpms off` would switch the in-cell touch off with the panel |
| **Sound** (speakers) | ✅ | Android's audioserver (AAudio) ← PulseAudio null sink |
| **Microphone** | ✅ | AAudio → FIFO → PulseAudio `module-pipe-source` |
| **Cameras** (front, back) | ✅ | Android's cameraserver + Camera2 NDK + Codec2 H.264 encoder → RTSP, 1280×720 |
| **Accelerometer, ambient light** | ✅ | MediaTek's legacy sensors HAL module `sensors.mt6768.so`, loaded directly |
| Bluetooth (BLE) | ✅ | raw HCI on `/dev/stpbt`; ESPHome Bluetooth proxy for Home Assistant |
| Hall sensor (`hall_irq`) | ⚪ untested | reports key codes 750–753; probably the pen/cover magnet |
| Stylus (Lenovo Tab Pen Plus) | ⚪ untested | |
| Vibrator, notification LEDs | ⚪ not fitted | |

## How it fits together

```
 ┌──────────────── Lenovo kernel 4.19 (stock), Android 13, Magisk in boot_a ─────────────────────────────────┐
 │ Android init (PID 1)                         Debian 12 arm64 chroot in /data/linux                         │
 │ ├─ vendor services: hwcomposer, audio HAL,   ├─ wpa_supplicant + udhcpc → wifi, sshd :2222                 │
 │ │  camera provider, sensors (stopped)        ├─ Sway (wlroots hwcomposer backend) ── your app (Qt Quick)   │
 │ ├─ audioserver, cameraserver                 │     └─ libhybris ── Halium bionic ── /vendor Mali blob      │
 │ ├─ zygote / system_server / UI: STOPPED      ├─ PulseAudio (null sink + mic source) ┐                      │
 │ ├─ fakeperm: stand-ins for system_server ◄───┼──────────────────────────────────────┼─ m7audio play / mic │
 │ └─ m7cam (Camera2 → H.264) ── tcp ──────────►├─ RTSP server                         │  m7sensors → pipe    │
 │    Magisk module m11linux: post-fs-data.sh → linux-boot.sh        tablethw.py (buttons, standby, MQTT)     │
 └────────────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

## Getting started

1. [Overview and requirements](docs/01-overview.md)
2. [Unlock the bootloader and root (mtkclient seccfg, Magisk in boot_a)](docs/02-unlock-and-root.md)
3. [Debian rootfs](docs/03-debian-rootfs.md)
4. [Boot module: Linux by default, Android on request](docs/04-boot-module.md)
5. [GPU: libhybris, Halium bionic, the libladder stub](docs/05-gpu-libhybris.md)
6. [Compositor: wlroots + Sway 1.6.1, the fence leak, touch, Qt](docs/06-sway.md)
7. [Camera, sound, microphone and sensors through Android's own services](docs/07-camera-sound-sensors.md)
8. [Buttons, standby, sensors and Bluetooth for Home Assistant](docs/08-hardware-services.md)
9. [Recovery, pitfalls and debugging](docs/09-pitfalls.md)

## Repository layout

| Path | What |
|---|---|
| `magisk-module/m11linux/` | the boot module (`post-fs-data.sh`, `linux-boot.sh`) |
| `patches/` | Sway 1.6.1 against Droidian's wlroots, wlroots for MTK, the M11 fence fixes (`wlroots-m11-fences.diff`, `hwc2-compat-readfence.py`) |
| `ladder/` | `libladder.so` stub source |
| `shim/` | `libm8shim.so`: Android 11 symbols Halium 11's hwcomposer compat layer needs on Android 12/13 |
| `scripts/` | Sway start script, example Sway config, libhybris environment |
| `android-side/` | NDK helpers: `fakeperm` (service stand-ins), `m7audio`, `m7cam`, `m7sensors`, start script, `build.sh` |
| `services/` | Linux side: `hw/tablethw.py`, `audio/` (PulseAudio), `camera/` (RTSP), `bluetooth/` (BLE proxy) |

The `m7*`/`m8*` names come from the earlier tablets; the same code runs on all three (`ARCH=arm64` for the M8/M11).
No binaries from Lenovo, MediaTek or Halium are included; the docs show where to get them.

## Status of this repo

Everything here runs on a real TB330FU (firmware `TB330FU_ROW_OPEN_USER_V14.218_T_ZUI_15.1.018_ST_231020`) as a wall
dashboard. If a step fails for you, please open an issue with the log.

## License

The scripts, docs and code in this repository are MIT licensed (see [LICENSE](LICENSE)). The patches in `patches/`
modify third-party projects and fall under their licenses: wlroots (MIT), Sway (MIT), libhybris compat layer
(Apache 2.0).
