# 6. Compositor: wlroots + Sway 1.6.1

**wlroots:** Droidian's fork with the hwcomposer backend (`https://github.com/droidian/wlroots`; tested at commit
`599e4aa4`), plus `patches/wlroots-droidian.diff`:
* no partial damage to the hwcomposer and a `glFinish()` before each swap (the MTK hwcomposer gets no fence),
* buffer age always unknown, and `wlr_egl_set_damage_region` a no-op (needed for PowerVR on the M8; harmless on Mali),
* **M11:** `patches/wlroots-m11-fences.diff` (see *The fence leak* below).

Install it to `/opt/wlr`.

**Sway 1.6.1** is the newest Sway that still builds against that wlroots (0.12 API), after
`patches/sway-1.6.1.diff` (API renames, `touch_frame` forwarding, running as root) and
`patches/sway-wlroots-compat.c` (two helper functions the old wlroots lacks; the diff already lists it in
`sway/meson.build` as `m7compat.c`):

```sh
git clone https://github.com/swaywm/sway && cd sway && git checkout 1.6.1
git apply ../patches/sway-1.6.1.diff && cp ../patches/sway-wlroots-compat.c sway/m7compat.c
meson setup build --prefix=/opt/wlr -Dwerror=false && ninja -C build install
```

Start it with `scripts/sway-start.sh` (the boot module does that). Sway's socket is `/tmp/xdg/wayland-1`.

## Touch

* The touchscreen is `himax-touchscreen` (the M8's is `fts_ts`; edit `scripts/sway-start.sh`). There is no udev in the chroot, so `sway-start.sh` writes the udev data libinput
  needs (`ID_INPUT_TOUCHSCREEN`, `ID_SEAT=seat1`).
* Sway already rotates touch together with `output * transform 90`: use **no** extra calibration matrix
  (`calibration_matrix 1 0 0 0 1 0`). A rotation matrix on top makes every tap land 180° off.
* `map_to_output *` does not mean "all outputs" in this Sway: it looks for an output named `*` and disables touch.
  Name the output (`HWCOMPOSER-1`).
* Sway 1.6.1 did not forward `touch_frame`; Qt waits for it before it delivers a tap. The diff adds it.

## Qt

Debian's arm64 Qt 5 is built for desktop OpenGL. On this GLES-only GPU install the GLES variants:
`libqt5gui5-gles libqt5quick5-gles`, and for building `qtbase5-gles-dev`. **Never install `qtbase5-dev`**: it
replaces the GLES Qt, and no Qt app gets an EGL surface anymore ("Cannot find EGLConfig", EGL error 0x3005).

Run your app as a Sway client: `WAYLAND_DISPLAY=wayland-1 EGL_PLATFORM=wayland QT_QPA_PLATFORM=wayland-egl` plus the
libhybris environment, and make it fullscreen with a `for_window` rule (`scripts/sway-config`).

Screenshots: `grim` worked on the M8 but hangs on the M11 (the hwcomposer backend has no screencopy there); ask someone to look at the screen.

## M11: the fence leak

On the M11 Sway first rendered, then after about ten seconds stopped accepting clients
(`Unable to accept IPC client connection: Too many open files`) and spun at 90 % CPU. `ls -l /proc/<sway>/fd` showed
~950 `anon_inode:sync_file`: one leaked fence per frame. The Mali driver and the MTK hwcomposer hand out real fences
where the M8's PowerVR handed out none. Two leaks, two fixes:

1. **Halium's hwc2 compat layer**: it has Android 11's 8-byte `Fence` inlined, while Android 13's constructor writes a
   vtable pointer first. The refcount is then kept in the wrong word, never reaches zero, and no `Fence` is ever freed:
   one fd *and* 64 bytes of heap per frame (21 MB/hour at 90 fps: out of memory after about ten days).
   `patches/hwc2-compat-fence.py` gives the library its own `Fence` again. An earlier version of this repo only
   replaced a `dup` in `readFence()`: that cured the fds, not the memory. Start from the original library.
2. **wlroots' hwcomposer backend**: `patches/wlroots-m11-fences.diff` waits for and closes the acquire fence before
   `setClientTarget`, keeps the present fence to wait on one frame later, and never attaches a fence to the buffer.
   Waiting for the present fence in the same frame halves the frame rate (45 instead of 90 fps).

How it was found, in case your tablet leaks somewhere else: `strace -f -y` shows which syscall returns the
surviving `sync_file` fds; then `gdb -p <sway>` with a breakpoint on bionic's `dup` (address = libc base from
`/proc/<pid>/maps` + the offset of `dup@@LIBC` from `nm -D`) and `p/x $x30` gives the caller; map that to a
library and the nearest exported symbol.

After both fixes the fd count stays at ~70, Sway's `[heap]` in `/proc/<pid>/smaps` stays flat and a trivial Qt Quick scene renders at 90 fps.

## M11: fullscreen

The `for_window [app_id=...] fullscreen enable` rule did not always apply. `scripts/sway-config` uses no borders and
no gaps, and enforces fullscreen once more a few seconds after start.
