#!/bin/bash
# Host-side only. Use an already authorized KBL adb connection.
set -eu
umask 077
if [ "$#" -ne 2 ]; then
  echo "usage: $0 SERIAL NEW_LOCAL_DIRECTORY" >&2
  exit 2
fi
serial=$1
out=$2
mkdir -- "$out"
read_device() {
  adb -s "$serial" shell -T "$1"
}
read_device 'id' > "$out/identity.txt"
read_device "cat /proc/sys/kernel/random/boot_id" > "$out/boot_id.txt" || echo "boot ID unavailable" >&2
read_device 'cat /proc/iomem' > "$out/iomem.txt"
read_device 'cat /proc/mounts' > "$out/mounts.txt"
if ! grep -q ' /sys/fs/pstore pstore ' "$out/mounts.txt"; then
  echo "pstore mount not found" >&2
  exit 3
fi
read_device 'ls -1 /sys/fs/pstore' > "$out/list.txt"
count=0
while IFS= read -r name; do
  [[ "$name" =~ ^[a-zA-Z0-9_]+-ramoops-[0-9]+(\.enc\.z)?$ ]] || continue
  read_device "cat /sys/fs/pstore/$name" > "$out/$name.partial"
  mv "$out/$name.partial" "$out/$name"
  count=$((count+1))
done < "$out/list.txt"
echo "Collected $count ramoops records"
