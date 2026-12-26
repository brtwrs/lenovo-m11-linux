# 9. Recovery, pitfalls and debugging

## Getting back to Android
* Volume UP during the first 20 s of a Linux boot → one Android boot. From Debian: `touch /root/android-once && reboot`.
* Ended up in Android unexpectedly? Magisk's safe mode disables the module (Volume DOWN during boot, or the boot-loop
  counter on an older module). Re-enable `m11linux` in the Magisk app, or `su -c rm /data/adb/modules/m11linux/disable`.

## An Android shell without USB
From Debian as root: `chroot /proc/1/root /system/bin/sh -c "..."` runs a command in Android's root, with root.
Handy once the tablet hangs on a wall (wifi adb is off on a stock build).

## The tablet froze: persistent log and watchdog
The kernel's watchdog only resets the tablet when a CPU stops; a hung userspace keeps it frozen for ever, and `/tmp`
and `dmesg` are gone after the reset. `watchdog/m11watch.c` writes a filtered kernel log plus a status line per minute
to `/data/adb/m11linux/kern.log`, keeps the last `console-ramoops` as `pstore.0`…`pstore.5`, and forces a warm reboot
when nothing can be started/written any more, or sway or the app use no CPU time at all, for 5 minutes (at most once
an hour, armed 10 minutes after boot). Build it in Debian (first lines of the file), copy it to
`/data/adb/m11linux/m11watch`; `linux-boot.sh` starts it. The process name of the app (`venster-bin`) is in the source.
* pstore is only visible on the Android side: from Debian `/proc/1/root/sys/fs/pstore`.
* **"Won't turn on" after a forced power-off with the charger connected**: it is in MediaTek's power-off charging mode
  with the screen dark. Hold the power button for about a second; a short tap is not enough. A warm reboot skips it.

## Things that cost time
* **Qt and `qtbase5-dev`**: installing it replaces the GLES Qt and breaks every Qt app (chapter 6).
* **Load average ~12–14 with an idle CPU**: about eleven MediaTek kernel threads (battery, charger, gauge, display
  watchdogs) sleep in state D, which Linux counts as load. Harmless, same in Android.
* **The IP address may change between boots** (DHCP); give the tablet a fixed lease in your router.
* **adb through a container** (LXC with USB passthrough): after a reboot the tablet gets a new USB device number
  and the container has no node for it. `mknod /dev/bus/usb/<bus>/<dev> c 189 <(bus-1)*128+dev-1>` instead of
  restarting the adb server (which drops your other devices).
* `pgrep -f`/`pkill -f` over ssh also match your own ssh command line. And a `/bin/sh script.sh` process is named
  after the script, not `sh`: look in `/proc/*/cmdline`.
* **No `dumpsys media.audio_flinger`** (chapter 7).

## M11 specifics
* **Never stop fakeperm while audioserver runs**: audioserver keeps the old (now dead) binder objects and sound hangs
  until the next reboot. To add a stand-in at runtime, start a second fakeperm: services that already exist are
  skipped, so it only registers the new ones.
* **Sway stops accepting clients after ~10 s**: the fence leak (chapter 6). Check `ls /proc/$(pidof sway)/fd | wc -l`.
* **Sway dies with a bus error at start**: the libladder stub is missing (chapter 5).
* **Tap-to-wake does nothing**: `standby_mode` must be `"black"`; with dpms the touch controller sleeps with the panel.
* **The camera times out**: check `debuggerd -b` on cameraserver (chapter 7); on Android 13 it is usually a missing
  stand-in.
