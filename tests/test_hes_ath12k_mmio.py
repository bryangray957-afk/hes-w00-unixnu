"""Exercise real scalar/bulk wrappers and complete PCI/MHI TUs on RAM."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
OVERLAY=ROOT/"third_party/ath12k-owned-pci"

def actual_wrappers(overlay_dir=OVERLAY):
    scalar=(overlay_dir/"shim/include/lx.h").read_text()
    scalar=scalar[scalar.index("/* io: BAR registers"):scalar.index("/* random */")]
    bulk=(overlay_dir/"shim/include/lx_os.h").read_text()
    bulk=bulk[bulk.index("/* device memory takes"):bulk.index("#define alloc_ordered_workqueue")]
    return scalar+"\n"+bulk

class Ath12kMmio(unittest.TestCase):
    def test_real_wrappers_and_pci_mhi_translation_units(self):
        with tempfile.TemporaryDirectory(prefix="hes-ath-mmio-") as folder:
            temp=Path(folder)
            header=temp/"actual-wrappers.h"
            header.write_text(actual_wrappers())
            for compiler, flags in (("gcc",["-O1","-g","-fsanitize=address,undefined", "-fno-omit-frame-pointer","-fno-pie","-no-pie"]),
                                    ("clang",["-O2"])):
                self.assertIsNotNone(shutil.which(compiler), compiler + " is required")
                binary=temp/compiler
                subprocess.run([compiler,"-std=c11","-Wall","-Wextra","-Werror",*flags,
                    "-Itests/fixtures/ath12k_mhi","-Itests/fixtures/ath12k_pci",
                    "-Ithird_party/ath12k-owned-pci/include",
                    '-DHES_TEST_MMIO_WRAPPERS="'+str(header)+'"',
                    "tests/test_hes_ath12k_mmio.c","-o",str(binary)],check=True,cwd=ROOT)
                subprocess.run([str(binary)],check=True,cwd=ROOT)

    def test_mmio_regressions_are_rejected(self):
        mutations = {
            "bhi_lower_bound_removed": (
                "third_party/ath12k-owned-pci/src/nw_pci.c",
                "if ((bhi & 3) || bhi < 0x4c || bhi > nw_board->bar_len ||\n      nw_board->bar_len - bhi < 0x40) return nw_io_fail(-EFAULT);",
                "if ((bhi & 3) || bhi > nw_board->bar_len ||\n      nw_board->bar_len - bhi < 0x40) return nw_io_fail(-EFAULT);",
            ),
            "mmio_check_allows_unaligned_bytes": (
                "third_party/ath12k-owned-pci/src/nw_pci.c",
                "if (!nw_board || !nw_board->io_fault || ((uintptr_t)nw_board->bar & 3) || ((uintptr_t)address & 3) ||\n      (bytes & 3) || !bar_span((const void *)address, bytes)) return nw_io_fail(-EFAULT);",
                "if (!nw_board || !nw_board->io_fault || !bar_span((const void *)address, bytes)) return nw_io_fail(-EFAULT);",
            ),
            "mhi_register_span_bypassed": (
                "third_party/ath12k-owned-pci/src/nw_mhi.c",
                "int rc = register_span(c, a);\n  return rc ? rc : nw_mmio_read32(a, out);",
                "(void)c;\n  return nw_mmio_read32(a, out);",
            ),
        }
        with tempfile.TemporaryDirectory(prefix="hes-mmio-negative-") as folder:
            base = Path(folder)
            (base / "tests").mkdir()
            for name in ("test_hes_ath12k_pci.c", "test_hes_ath12k_mmio.c"):
                shutil.copyfile(ROOT / "tests" / name, base / "tests" / name)
            shutil.copytree(ROOT / "tests/fixtures", base / "tests/fixtures")
            shutil.copytree(OVERLAY, base / "third_party/ath12k-owned-pci")
            header = base / "actual-wrappers.h"
            header.write_text(actual_wrappers(base / "third_party/ath12k-owned-pci"))
            for name, (rel, before, after) in mutations.items():
                target = base / rel
                original = target.read_text()
                self.assertEqual(original.count(before), 1, name)
                target.write_text(original.replace(before, after))
                try:
                    binary = base / name
                    subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O1",
                        "-Itests/fixtures/ath12k_mhi", "-Itests/fixtures/ath12k_pci",
                        "-Ithird_party/ath12k-owned-pci/include",
                        '-DHES_TEST_MMIO_WRAPPERS="' + str(header) + '"',
                        "tests/test_hes_ath12k_mmio.c", "-o", str(binary)], check=True, cwd=base)
                    result = subprocess.run([str(binary)], cwd=base, capture_output=True, text=True)
                    self.assertNotEqual(result.returncode, 0, name)
                    self.assertIn("Assertion", result.stderr, name)
                    print("MMIO negative regression rejected: " + name)
                finally:
                    target.write_text(original)

if __name__=="__main__":
    unittest.main()
