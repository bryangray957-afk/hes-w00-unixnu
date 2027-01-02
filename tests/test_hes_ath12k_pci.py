"""Host-test the complete overlaid PCI translation unit with RAM callbacks."""
from pathlib import Path
import hashlib
import importlib.util
import json
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class Ath12kPci(unittest.TestCase):
    def test_regressions_are_rejected(self):
        source = ROOT / "third_party/ath12k-owned-pci/src/nw_pci.c"
        mutations = {
            "rounding_past_capacity": (
                "while (count <= maximum / 2) count <<= 1;",
                "while (count < maximum) count <<= 1;"),
            "release_without_disable": (
                "if (!irq_disable()) { g_irq.quarantined = true; pci_fault(-EIO); return; }",
                "if (false) { g_irq.quarantined = true; pci_fault(-EIO); return; }"),
            "physical_pointer_fallback": (
                "pa > UINT64_MAX - (n - 1)) return 0;",
                "pa > UINT64_MAX - (n - 1)) return (void *)(uintptr_t)pa;"),
        }
        with tempfile.TemporaryDirectory(prefix="hes-pci-negative-") as folder:
            base = Path(folder)
            (base / "tests").mkdir()
            shutil.copyfile(ROOT / "tests/test_hes_ath12k_pci.c", base / "tests/test_hes_ath12k_pci.c")
            shutil.copytree(ROOT / "tests/fixtures", base / "tests/fixtures")
            shutil.copytree(source.parents[1], base / "third_party/ath12k-owned-pci")
            for name, (before, after) in mutations.items():
                text = source.read_text()
                self.assertEqual(text.count(before), 1, name)
                (base / source.relative_to(ROOT)).write_text(text.replace(before, after))
                binary = base / name
                subprocess.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O1",
                    "-Itests/fixtures/ath12k_pci", "-Ithird_party/ath12k-owned-pci/include",
                    "tests/test_hes_ath12k_pci.c", "-o", str(binary)], check=True, cwd=base)
                result = subprocess.run([str(binary)], cwd=base, capture_output=True, text=True)
                self.assertNotEqual(result.returncode, 0, name)
                self.assertIn("Assertion", result.stderr, name)
                print("PCI negative regression rejected: " + name)

    def test_source_provenance_and_output_guard(self):
        overlay = ROOT / "third_party/ath12k-owned-pci"
        manifest = json.loads((overlay / "source_manifest.json").read_text())
        spec = importlib.util.spec_from_file_location("prepare_pci", ROOT / "scripts/prepare-hes-ath12k-pci.py")
        helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(helper)
        for name, record in manifest["files"].items():
            self.assertEqual(hashlib.sha256((overlay / name).read_bytes()).hexdigest(),
                             record["modified_sha256"])
        with tempfile.TemporaryDirectory(prefix="hes-pci-pin-") as folder:
            base = Path(folder)
            component = base / "unsupported"
            component.mkdir()
            for name in manifest["files"]:
                path = component / name
                path.parent.mkdir(exist_ok=True)
                path.write_text("unsupported version\n")
            with self.assertRaises(ValueError):
                helper.prepare(component, base / "output")
            self.assertFalse((base / "output").exists())
            with self.assertRaises(ValueError):
                helper.prepare(component, component / "nested")
            with self.assertRaises(ValueError):
                helper.prepare(component, component)

    def test_actual_pci_translation_unit(self):
        with tempfile.TemporaryDirectory(prefix="hes-ath12k-pci-") as folder:
            for compiler, flags in (("gcc", ["-O1", "-g", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]),
                    ("clang", ["-O2"])):
                self.assertIsNotNone(shutil.which(compiler), compiler + " is required")
                binary = Path(folder) / compiler
                command = [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror", *flags,
                    "-Itests/fixtures/ath12k_pci", "-Ithird_party/ath12k-owned-pci/include",
                    "tests/test_hes_ath12k_pci.c", "-o", str(binary)]
                subprocess.run(command, check=True, cwd=ROOT)
                subprocess.run([str(binary)], check=True, cwd=ROOT)

if __name__ == "__main__":
    unittest.main()
