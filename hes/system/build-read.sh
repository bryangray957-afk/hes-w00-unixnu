#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
base=private/d105-work
out=$base/deploy
src=hes/system
inc=upstream/out/feeds/mu_basecore-8f10084c/MdePkg/Include
python3 "$src/read_pins.py" > "$out/hes_pins.h"
clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I"$out" "$src/hes_read.c" "$src/test_read.c" -o "$out/test-read"
"$out/test-read" "$base"/plan256/run/postboot/new-{primary,backup}.bin "$base/hes-system.shngroot"
for file in hes_read read_efi; do
 /opt/homebrew/opt/llvm/bin/clang --target=aarch64-pc-windows-msvc -ffreestanding -fshort-wchar -Os -fno-stack-protector -I"$inc/AArch64" -I"$inc" -I"$out" -c "$src/$file.c" -o "$out/$file.obj"
done
lld-link /machine:arm64 /subsystem:efi_application /entry:Probe /nodefaultlib /out:"$out/read.efi" "$out/hes_read.obj" "$out/read_efi.obj"
clang -target arm64e-apple-macos15 -ffreestanding -fno-stack-protector -Os -I"$out" -c "$src/hes_read.c" -o "$out/hes_read.o"
file "$out/read.efi" "$out/hes_read.o"
