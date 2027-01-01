#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
src=hes/system
[[ $# == 1 && "$1" =~ ^[bB][d-fD-F][0-9a-fA-F]{2}0000$ ]] || exit 2
slot=$(( (16#$1 - 0xb8000000) >> 16 ))
(( slot >= 0x522 && slot < 2048 )) || exit 2
out=private/d126-work/scan-$1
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
cc=(/opt/homebrew/opt/llvm/bin/clang --target=aarch64-pc-windows-msvc -ffreestanding -fshort-wchar -Os -fno-stack-protector -I"$inc/AArch64" -I"$inc" -I"$out" -DHES_D123 -DHES_FIRST_SLOT="$slot")
for file in hes_read read_efi; do
 "${cc[@]}" -c "$src/$file.c" -o "$out/$file.obj"
done
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined "$src/test-window123.c" -o "$out/test-window123"
"$out/test-window123"
lld-link /machine:arm64 /subsystem:efi_application /entry:Probe /nodefaultlib /timestamp:0 /out:"$out/window123.efi" "$out/"{hes_read,read_efi}.obj
(cd "$out" && shasum -a 256 window123.efi > SHA256SUMS && shasum -a 256 -c SHA256SUMS)
