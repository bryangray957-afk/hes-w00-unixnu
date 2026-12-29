#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT_DIR="${SCRIPT_DIR}/out"
mkdir -p "${OUT_DIR}"

CFLAGS=(
  --target=aarch64-unknown-windows
  -std=c11
  -ffreestanding
  -fno-stack-protector
  -fno-stack-check
  -mno-stack-arg-probe
  -fno-builtin
  -fno-jump-tables
  -mgeneral-regs-only
  -mbranch-protection=bti
  -fshort-wchar
  -O2
  -Wall -Wextra -Werror
)

inspect_efi() {
  local out="$1"
  echo "--- PE HEADERS & SECTIONS ---"
  llvm-readobj --file-headers --sections --coff-imports "${OUT_DIR}/${out}" | head -n 45 || true

  echo "--- BASE RELOCATIONS ---"
  llvm-readobj --coff-basereloc "${OUT_DIR}/${out}" || true

  echo "--- ENTRY POINT DISASM ---"
  local entry_rva
  entry_rva="$(llvm-readobj --file-headers "${OUT_DIR}/${out}" | awk '/AddressOfEntryPoint:/ {print $2; exit}')"
  local img_base
  img_base="$(llvm-readobj --file-headers "${OUT_DIR}/${out}" | awk '/ImageBase:/ {print $2; exit}')"
  local start_va
  start_va="$(python3 -c "print(hex(${img_base} + ${entry_rva}))")"
  local stop_va
  stop_va="$(python3 -c "print(hex(${img_base} + ${entry_rva} + 0x20))")"
  llvm-objdump -d --start-address="${start_va}" --stop-address="${stop_va}" "${OUT_DIR}/${out}" || true

  echo "--- SHA256 & SIZE ---"
  sha256sum "${OUT_DIR}/${out}"
  ls -la "${OUT_DIR}/${out}"
}

build_efi() {
  local src="$1"
  local obj="$2"
  local out="$3"

  echo "=========================================="
  echo "Building ${out}"
  echo "=========================================="
  clang "${CFLAGS[@]}" -c "${SCRIPT_DIR}/${src}" -o "${OUT_DIR}/${obj}"
  lld-link \
    /subsystem:efi_application \
    /nodefaultlib \
    /entry:efi_main \
    /machine:arm64 \
    /out:"${OUT_DIR}/${out}" \
    "${OUT_DIR}/${obj}"
  inspect_efi "${out}"
}

build_efi "hes_ping_ret.c"  "hes_ping_ret.obj"  "hes-ping-ret.efi"
build_efi "hes_ping_exit.c" "hes_ping_exit.obj" "hes-ping-exit.efi"
build_efi "hes_probe.c"     "hes_probe.obj"     "hes-probe.efi"

FD_PATH="${SCRIPT_DIR}/../out/uefi/SILICIUM_UEFI-RELEASE.fd"
if [[ -f "${FD_PATH}" ]]; then
  echo "=========================================="
  echo "Building hes-chain.efi (embedding SILICIUM_UEFI-RELEASE.fd)"
  echo "=========================================="
  clang "${CFLAGS[@]}" -c "${SCRIPT_DIR}/hes_chain.c" -o "${OUT_DIR}/hes_chain.obj"
  (
    cd "${SCRIPT_DIR}"
    clang --target=aarch64-unknown-windows -c "hes_chain_blob.S" -o "${OUT_DIR}/hes_chain_blob.obj"
  )
  lld-link \
    /subsystem:efi_application \
    /nodefaultlib \
    /entry:efi_main \
    /machine:arm64 \
    /out:"${OUT_DIR}/hes-chain.efi" \
    "${OUT_DIR}/hes_chain.obj" \
    "${OUT_DIR}/hes_chain_blob.obj"
  inspect_efi "hes-chain.efi"
else
  echo "SKIP hes-chain.efi: missing ${FD_PATH}"
fi
