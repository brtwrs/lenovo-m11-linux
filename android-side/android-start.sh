#!/system/bin/sh
# Android side of sound, microphone, camera and sensors on the Tab M11 (TB330FU, Android 13) in Linux mode.
# Started by linux-boot.sh when /root/autostart-media exists in the Debian rootfs. Everything lives in $D:
#   fakeperm, m7audio, m7cam, m7sensors   (android-side/build.sh)
#   vlib/                                 (copies of the vendor sensors HAL module, see below)
#   volume   (optional: 0..15, default 15)
#   camera   (optional: 0 = back, 1 = front; default 1)
D=/data/adb/m11media; cd $D || exit 1     # root only (chmod 700): these binaries run as root
exec >>$D/start.log 2>&1; echo "== $(date) android-start"

# Stand-ins for system_server's services. Without them audioserver waits for "activity" while starting its audio
# policy, every permission check hangs, the FastMixer never writes (scheduling_policy), MediaCodec waits for
# package_native and the camera service refuses connections (processinfo). See docs/07.
( while true; do ./fakeperm; echo "$(date +%T) fakeperm stopped"; sleep 3; done ) &
for i in $(seq 90); do service check media.audio_policy | grep -q found && break; sleep 1; done
echo "audio_policy after ${i}s"; sleep 2

# Sound: only the music stream volume (initialising every stream made the MTK HAL hang), then PulseAudio's
# null-sink monitor (unix socket inside the chroot) through audioserver. Don't record while playing on the M8:
# after a volume change the MTK HAL can hang on the next recording, and audioserver aborts and restarts.
VOL=$(cat $D/volume 2>/dev/null || echo 15)
./m7audio volume $VOL
# the volume goes along: m7audio sets it again whenever it opens the speaker (audioserver restarts forget it)
( while true; do ./m7audio play /data/linux/run/m7pulse/pcm $VOL </dev/null >>$D/m7audio.log 2>&1; echo "$(date +%T) m7audio stopped"; sleep 3; done ) &
# Microphone: mono 48 kHz into the FIFO that PulseAudio's module-pipe-source reads (services/audio/m7.pa)
( while true; do ./m7audio mic /data/linux/run/m7pulse/mic </dev/null >>$D/mic.log 2>&1; echo "$(date +%T) mic stopped"; sleep 5; done ) &

# Camera: Android's own cameraserver works with fakeperm, but refuses clients until it has been told that user 0
# is active (system_server normally does that): ICameraService.notifySystemEvent(EVENT_USER_SWITCHED=1, [0]),
# transaction 17 on Android 12, 19 on Android 13 (two torch methods were added before it; read from
# BpCameraService in libcamera_client.so). Android 13 also needs the media.camera.proxy and SurfaceFlinger
# stand-ins in fakeperm, see docs/07.
for i in $(seq 30); do service check media.camera | grep -q found && break; sleep 1; done
[ "$(getprop ro.build.version.sdk)" -ge 33 ] && T=19 || T=17
service call media.camera $T i32 1 i32 1 i32 0 >/dev/null
CAM=$(cat $D/camera 2>/dev/null || echo 1)
( while true; do ./m7cam $CAM 8093 1280 720 </dev/null >>$D/m7cam.log 2>&1; echo "$(date +%T) m7cam stopped"; sleep 3; done ) &

# Sensors (accelerometer, light): MediaTek's legacy sensors HAL module, copied to vlib/ because the linker won't let
# a binary outside /vendor load from /vendor. Android's own sensors HAL service reads the same devices and nobody
# uses it in Linux mode: stop it. m7sensors writes JSON lines into the pipe the Linux side creates.
mkdir -p $D/vlib
for f in /vendor/lib64/hw/sensors.*.so /vendor/lib64/libksensor.so /vendor/lib64/libaedv.so; do
  [ -f $D/vlib/${f##*/} ] || cp $f $D/vlib/
done
stop vendor.sensors-hal-2-0-multihal
P=/data/linux/run/m7sensors/stream
MODULE=$(ls $D/vlib/sensors.*.so | head -1)
( while true; do
    if [ -p $P ]; then M7SENSORS_MODULE=$MODULE LD_LIBRARY_PATH=$D/vlib ./m7sensors stream >$P 2>>$D/sensors.log; fi
    sleep 3
  done ) &
echo started
