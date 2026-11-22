# 2. Unlock the bootloader and root

The M11 refuses the normal route: `fastboot flashing unlock` is an unknown command, and `fastboot oem unlock` answers
**`Sn Image Auth fail`**: Lenovo wants a signed unlock file (`sn.img`), and its unlock site only serves Chinese ZUI
devices with an IMEI. The way around it is mtkclient: from BROM mode it can switch the lock state in `seccfg`
itself. That does **not** wipe the tablet: our M11 kept its data and apps.

`getprop sys.oem_unlock_allowed` must be `1` (Developer options → OEM unlocking).

## 2.1 BROM backup (do this first)

Power off, start mtkclient, then hold **Vol+ and Vol−** and plug in USB. mtkclient's Kamakiri payload works on the
mt6768 (hwcode `0x707`):

```sh
python3 mtk.py rl backup/ --skip userdata
```

On our run `super` failed halfway with USB errors (11 GB at ~9 MB/s), and so did the two partitions after it. That
is fine: everything that matters comes before it (`nvram`, `nvdata`, `nvcfg`, `persist`, `proinfo`, `protect1/2`,
`seccfg`, `boot_a/b`, `vbmeta*`, `lk`, `tee`). Keep the backup.

## 2.2 Patch boot_a with Magisk (on the tablet, before unlocking)

The ramdisk is in `boot_a` (header v2; `init_boot_a` and `vendor_boot_a` in the backup are all zeroes). Patch it on
the tablet with the arm64 tools from the Magisk APK: put `boot_patch.sh`, `util_functions.sh` and
`lib/arm64-v8a/lib{magiskboot,magisk,magiskinit,magiskpolicy,init-ld,busybox}.so` (renamed without `lib` and `.so`)
in `/data/local/tmp/mp`, then:

```sh
adb push backup/boot_a.bin /data/local/tmp/mp/boot.img
adb shell 'cd /data/local/tmp/mp && chmod 755 * && KEEPVERITY=true KEEPFORCEENCRYPT=true ./busybox sh boot_patch.sh boot.img'
adb pull /data/local/tmp/mp/new-boot.img magisk-boot_a.img
adb install Magisk-v31.1.apk
```

## 2.3 Unlock seccfg and write the patched boot, in one BROM session

```sh
python3 mtk.py multi "da seccfg unlock;w boot_a /full/path/to/magisk-boot_a.img"
```

Expect `Detected V4 Lockstate`, `Successfully wrote seccfg.` and the write to `boot_a`. Unplug, hold Power ~10 s.
The tablet shows an orange-state warning and boots Android as before; `getprop ro.boot.verifiedbootstate` is now
`orange`. If it does not boot, write `boot_a.bin` from the backup back the same way.

## 2.4 Root for the shell

Open the Magisk app (it may reboot once for "additional setup"), then Superuser → **+** → tick **Shell**. Check
`adb shell su -c id`. For remote work, add your adb key to `/data/misc/adb/adb_keys` and
`setprop persist.adb.tcp.port 5555`.
