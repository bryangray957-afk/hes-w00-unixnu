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
        import shlex
        overlay = ROOT / "third_party/ath12k-owned-pci"
        manifest = json.loads((overlay / "source_manifest.json").read_text())
        spec = importlib.util.spec_from_file_location("prepare_pci", ROOT / "scripts/prepare-hes-ath12k-pci.py")
        helper = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(helper)
        actual_files = set()
        for sub in ("include", "shim", "src"):
            sub_root = overlay / sub
            if sub_root.exists():
                for entry in sub_root.rglob("*"):
                    if entry.is_file() or entry.is_symlink():
                        actual_files.add(entry.relative_to(overlay).as_posix())
        self.assertEqual(actual_files, set(manifest["files"].keys()))
        for name, record in manifest["files"].items():
            self.assertEqual(hashlib.sha256((overlay / name).read_bytes()).hexdigest(),
                             record["modified_sha256"])
        with tempfile.TemporaryDirectory(prefix="hes-pci-pin-") as folder:
            base = Path(folder)
            component = base / "unsupported"
            component.mkdir()
            for name in manifest["files"]:
                path = component / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text("unsupported version\n")
            with self.assertRaises(ValueError):
                helper.prepare(component, base / "output")
            self.assertFalse((base / "output").exists())
            with self.assertRaises(ValueError):
                helper.prepare(component, component / "nested")
            with self.assertRaises(ValueError):
                helper.prepare(component, component)
        # Verify shadow include resolution prevents quoted includes from escaping
        # back into an unpatched component directory.
        with tempfile.TemporaryDirectory(prefix="hes-shadow-inc-") as folder:
            base = Path(folder)
            component = base / "component"
            (component / "shim/include").mkdir(parents=True)
            (component / "include").mkdir(parents=True)
            (component / "src").mkdir(parents=True)
            (component / "shim/include/lx_pci.h").write_text('#include "lx_os.h"\n')
            (component / "shim/include/lx_os.h").write_text('#include "lx.h"\n')
            (component / "shim/include/lx.h").write_text("int from_component(void);\n")
            (component / "include/nw_abi.h").write_text("int abi_component(void);\n")
            for name in manifest["files"]:
                target = component / name
                target.parent.mkdir(parents=True, exist_ok=True)
                if not target.exists():
                    target.write_text("stub\n")
            fake_manifest = {
                "repository": manifest["repository"],
                "commit": manifest["commit"],
                "shadow_include_dirs": ["include", "shim/include"],
                "files": {},
            }
            fake_overlay = base / "overlay"
            fake_overlay.mkdir()
            for name in ("shim/include/lx.h", "include/nw_abi.h"):
                src_bytes = (component / name).read_bytes()
                mod_bytes = b"int patched_ok(void);\n" if name.endswith("lx.h") else b"int abi_patched(void);\n"
                mod_path = fake_overlay / name
                mod_path.parent.mkdir(parents=True, exist_ok=True)
                mod_path.write_bytes(mod_bytes)
                fake_manifest["files"][name] = {
                    "source_sha256": hashlib.sha256(src_bytes).hexdigest(),
                    "modified_sha256": hashlib.sha256(mod_bytes).hexdigest(),
                }
            (fake_overlay / "source_manifest.json").write_text(json.dumps(fake_manifest))
            old_overlay = helper.OVERLAY
            try:
                helper.OVERLAY = fake_overlay
                dest = helper.prepare(component, base / "prepared")
            finally:
                helper.OVERLAY = old_overlay
            probe = base / "probe.c"
            probe.write_text('#include "nw_abi.h"\nint use_probe(void) { return patched_ok() + abi_patched(); }\n')
            depfile = base / "probe.d"
            subprocess.run(["gcc", "-c", "-include", "lx_pci.h",
                "-I", str(dest / "shim/include"), "-I", str(dest / "include"),
                "-MD", "-MF", str(depfile), str(probe), "-o", str(base / "probe.o")],
                check=True)
            deps = {Path(tok).resolve() for tok in shlex.split(depfile.read_text().replace("\\\n", " ").split(":", 1)[1])}
            self.assertIn((dest / "shim/include/lx_pci.h").resolve(), deps)
            self.assertIn((dest / "shim/include/lx_os.h").resolve(), deps)
            self.assertIn((dest / "shim/include/lx.h").resolve(), deps)
            self.assertIn((dest / "include/nw_abi.h").resolve(), deps)
            self.assertNotIn((component / "shim/include/lx.h").resolve(), deps)
            self.assertNotIn((component / "shim/include/lx_os.h").resolve(), deps)
            self.assertNotIn((component / "include/nw_abi.h").resolve(), deps)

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
