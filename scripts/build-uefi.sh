#!/usr/bin/env bash
# Build clean-room hes-w00Pkg SILICIUM_UEFI.fd in WSL2 (zero storage DXEs).
# HES_PHASE=1 (default): FV-embedded 4 MiB FAT16 UniXNU menu -> out/uefi/SILICIUM_UEFI-<TARGET>.fd
# HES_PHASE=2:           RAM-passed FAT32/UNXNFAT1 payload    -> out/uefi/SILICIUM_UEFI-phase2-<TARGET>.fd
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
MU="${UNIXNU_UEFI:-/root/work/Mu-Silicium}"
TARGET="${1:-RELEASE}"
HES_PHASE="${HES_PHASE:-1}"

if [[ -d /root/work/edk2-venv/bin ]]; then
  export PATH="/root/work/edk2-venv/bin:${PATH}"
fi
export CLANG_BIN="/usr/bin/"
export CLANGPDB_AARCH64_PREFIX="aarch64-linux-gnu-"
export HES_PHASE
export UNIXNU_UEFI="${MU}"
export UNIXNU_DEVICE="${ROOT}"

mkdir -p "${ROOT}/out/uefi"

echo "[*] Syncing hes-w00Pkg overlay (HES_PHASE=${HES_PHASE}) -> ${MU}"
python3 "${ROOT}/scripts/sync-uefi-hes-w00.py"

if [[ "${HES_PHASE}" == "1" ]]; then
  cat > "${ROOT}/out/uefi/unixnu-phase1.toml" <<'EOF'
version = 1
[boot]
timeout = -1
default = "reset"
[ui]
title = "Honor WIN Tablet (HES-W00) UniXNU Phase 1"
[kits]
autoload = false

[[entry]]
id = "reset"
title = "Restart Device"
type = "action"
action = "reset"

[[entry]]
id = "shutdown"
title = "Power Off"
type = "action"
action = "shutdown"
EOF

  PAYLOAD_DIR="${MU}/Platforms/Honor/hes-w00Pkg/Payload"
  mkdir -p "${PAYLOAD_DIR}"
  rm -f "${PAYLOAD_DIR}/phase1-menu.img"
  truncate -s 4194304 "${PAYLOAD_DIR}/phase1-menu.img"
  mformat -i "${PAYLOAD_DIR}/phase1-menu.img" -v HESW00P1 ::
  mmd -i "${PAYLOAD_DIR}/phase1-menu.img" ::/EFI ::/EFI/UniXNU
  mcopy -i "${PAYLOAD_DIR}/phase1-menu.img" "${ROOT}/out/uefi/unixnu-phase1.toml" ::/EFI/UniXNU/unixnu.toml
  mdir -i "${PAYLOAD_DIR}/phase1-menu.img" ::/EFI/UniXNU
else
  rm -f "${MU}/Platforms/Honor/hes-w00Pkg/Payload/phase1-menu.img"
fi

# Ensure EDK2 extdeps are installed
cd "${MU}"
git config --global --add safe.directory '*' || true
if [ ! -f Mu_Basecore/CryptoPkg/Binaries/onecrypto-bin_extdep/extdep_state.yaml ] || \
   [ ! -f Mu_Basecore/BaseTools/Bin/Mu-Basetools_extdep/extdep_state.yaml ]; then
  echo "[*] Running DeviceBuild.py --update to fetch EDK2 extdeps..."
  python3 Platforms/Honor/hes-w00Pkg/DeviceBuild.py --update
fi

# Prevent Phase 1 / Phase 2 FV cross-contamination when reusing Build/ directory.
FV_DIR="${MU}/Build/hes-w00Pkg/${TARGET}_CLANGPDB/FV"
PHASE_STAMP="${MU}/Build/hes-w00Pkg/.hes_phase"
PREV_PHASE=""
if [[ -f "${PHASE_STAMP}" ]]; then
  PREV_PHASE="$(cat "${PHASE_STAMP}" || true)"
fi
DO_CLEAN="${CLEAN:-0}"
if [[ "${PREV_PHASE}" != "${HES_PHASE}" ]]; then
  echo "[*] HES_PHASE changed (${PREV_PHASE:-none} -> ${HES_PHASE}); cleaning FV & build dir..."
  rm -rf "${FV_DIR}"
  DO_CLEAN="1"
fi

echo "[*] Building hes-w00Pkg (HES_PHASE=${HES_PHASE}, target=${TARGET}, clean=${DO_CLEAN})..."
if [ "${DO_CLEAN}" = "1" ]; then
  python3 build_uefi.py -d hes-w00 -r "${TARGET}" -c
else
  python3 build_uefi.py -d hes-w00 -r "${TARGET}"
fi
mkdir -p "${MU}/Build/hes-w00Pkg"
echo "${HES_PHASE}" > "${PHASE_STAMP}"

if [[ "${HES_PHASE}" == "1" ]]; then
  OUT_FD="${ROOT}/out/uefi/SILICIUM_UEFI-${TARGET}.fd"
  OUT_FV="${ROOT}/out/uefi/FVMAIN.Fv"
else
  OUT_FD="${ROOT}/out/uefi/SILICIUM_UEFI-phase2-${TARGET}.fd"
  OUT_FV="${ROOT}/out/uefi/FVMAIN-phase2.Fv"
fi

cp -v "${FV_DIR}/SILICIUM_UEFI.fd" "${OUT_FD}"
cp -v "${FV_DIR}/FVMAIN.Fv" "${OUT_FV}"

echo "=== SHA256 (HES_PHASE=${HES_PHASE}) ==="
sha256sum "${OUT_FD}" "${OUT_FV}"
ls -la "${OUT_FD}" "${OUT_FV}"
