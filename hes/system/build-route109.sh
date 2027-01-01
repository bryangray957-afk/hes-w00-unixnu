#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
src=hes/system
out=private/d109-work
inc=upstream/out/feeds/mu_basecore-8f10084c/MdePkg/Include
mkdir -p "$out"
for t in hes/display/test-smmu108.cpp "$src/test-route109.cpp"; do
 exe="$out/$(basename "$t" .cpp)"
 xcrun clang++ -std=c++17 -fsanitize=address,undefined "$t" -o "$exe"
 "$exe"
done
python3 "$src/read_pins.py" > "$out/hes_pins.h"
cmp "$out/hes_pins.h" private/d105-work/deploy/hes_pins.h
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" "$src/hes_read.c" "$src/test_read.c" -o "$out/test-read"
"$out/test-read" private/d105-work/plan256/run/postboot/new-{primary,backup}.bin private/d105-work/hes-system.shngroot
cc=(/opt/homebrew/opt/llvm/bin/clang --target=aarch64-pc-windows-msvc -ffreestanding -fshort-wchar -Os -fno-stack-protector -I"$inc/AArch64" -I"$inc" -I"$out" -DHES_D109)
for file in hes_read read_efi; do
 "${cc[@]}" -c "$src/$file.c" -o "$out/$file.obj"
done
for report in Summary Smr S2cr Mode; do
 name=route109
 if [[ $report != Summary ]]; then name=route109-$report; fi
 option="-DHES_REPORT=$report"
 if [[ $report == Mode ]]; then option=-DHES_BANK_MODE; fi
 "${cc[@]}" -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra -Werror "$option" -c "$src/route109.cpp" -o "$out/$name.obj"
 lld-link /machine:arm64 /subsystem:efi_application /entry:Probe /nodefaultlib /timestamp:0 /out:"$out/$name.efi" "$out/"{hes_read,read_efi,"$name"}.obj
done
(cd "$out" && shasum -a 256 route109{,-Smr,-S2cr,-Mode}.efi > SHA256SUMS && shasum -a 256 -c SHA256SUMS)
