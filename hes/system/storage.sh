#!/bin/bash
# Read-only Android storage inventory. No partition writes, mounts or changes.
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
serial="${ANDROID_SERIAL:?Set ANDROID_SERIAL}"
adb -s "$serial" get-state | grep -qx device
[[ $(adb -s "$serial" shell getprop ro.product.model | tr -d '\r') == *HES-W00* ]] || { echo "HES-W00 model not confirmed"; exit 1; }
adb -s "$serial" shell '
getprop ro.product.model
getprop ro.boot.slot_suffix
df -k /data
ls -l /dev/block/by-name/unixnu /dev/block/by-name/userdata 2>/dev/null
for dev in /sys/class/block/sd*; do
  [ -r "$dev/size" ] || continue
  echo "${dev##*/} start512=$(cat "$dev/start" 2>/dev/null) size512=$(cat "$dev/size")"
  grep "^PARTNAME=" "$dev/uevent"
done
grep " /data " /proc/mounts | cut -d " " -f 1-3
' | tee private/d105-work/storage.txt
