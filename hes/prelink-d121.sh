#!/bin/bash
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
umask 077
root=$PWD
output="$PWD/private/d121-work"
if [[ "${HES_KERNEL_ONLY:-0}" == 1 ]]; then output=${HES_KERNEL_OUT:?}; fi
if [[ ! -f "$HES_KERNELCACHE" ]]; then
[[ "$HES_KERNELCACHE" == "$root/private/d12-work/mac17j" ]] || { echo "Custom HES_KERNELCACHE not found" >&2; exit 1; }
mkdir -p "$root/private/d12-work"
"$PYTHON" - <<'PY'
import runpy,os
v=runpy.run_path('hes/gpu/kernelcache.py')
open(os.environ['HES_KERNELCACHE'],'xb').write(v['buf'].raw[:v['n']])
PY
fi
echo "d1003b5143ffd88439b4d45b6017f587171cfe6855660bed05370a2ea5db9fe9  $HES_KERNELCACHE" | shasum -a256 -c -
cd upstream/out/hes/macos-27.3-26C5035r/hes_macos/tree
extra=(--page-size "${HES_PAGE_SIZE:-4096}")
if [[ "${HES_ACTIVE_BATCH:-0}" == 1 ]]; then extra+=(--root com.apple.filesystems.apfs); fi
if [[ "${HES_SYSTEM_ROOT:-0}" == 1 ]]; then extra+=(--root com.apple.AppleFSCompression.AppleFSCompressionTypeZlib); fi
if [[ "${HES_DATA_ROOT:-0}" == 1 ]]; then
    roots=$("$PYTHON" -B "$root/hes/scripts/hes_prelink.py")
    while IFS= read -r bundle; do extra+=(--root "$bundle"); done <<< "$roots"
fi
"$PYTHON" "$root/hes/scripts/hes-aes-link.py" ${extra[@]+"${extra[@]}"} --kernel build/xnu/ios-obj/*/mach*.unstripped.noctf --prelinked "$HES_KERNELCACHE" --slide=0 --root com.apple.security.AppleImage4 --root com.apple.security.Image4 --root com.apple.kext.CoreTrust --root com.apple.driver.AppleMobileFileIntegrity --early-security-init com.apple.driver.AppleMobileFileIntegrity=0xfffffe0009840dd4 --root com.apple.iokit.IOStorageFamily --root com.apple.filesystems.hfs.kext --root com.apple.filesystems.tmpfs --root com.apple.iokit.IOSurface --root com.apple.iokit.IOMobileGraphicsFamily --output "$output/kernel.macho"
