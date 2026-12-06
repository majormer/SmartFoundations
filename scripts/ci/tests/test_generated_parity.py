"""Run the verification entry points against good and deliberately stale fixture copies."""
from pathlib import Path
import json
import shutil
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
CSV = Path("Content/Data/BuildableSizes.csv")
DATA = Path("Source/SmartFoundations/Private/Data/SFBuildableSizeRegistry_Data.cpp")
CTOR = Path("Source/SmartFoundations/Private/Config/SmartFoundationsModConfiguration.cpp")
HEADER = Path("Source/SmartFoundations/Public/Config/Smart_ConfigStruct.h")
GEN = Path("scripts/gen_size_registry.py")
OLD_CHECK = Path("scripts/extract_size_registry.py")
CONFIG = Path("scripts/ci/check_mod_settings.py")


class GeneratedParityTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        for relative in (CSV, DATA, CTOR, HEADER, GEN, OLD_CHECK, CONFIG):
            path = self.root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(REPO / relative, path)

    def check(self, expected, *args):
        result = subprocess.run([sys.executable, *args], cwd=self.root, capture_output=True, text=True)
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def test_registry(self):
        self.check(0, GEN, "--check")
        source = self.root / CSV
        data = self.root / DATA
        original = source.read_text(encoding="utf-8")
        compiled = data.read_bytes()
        source.unlink()
        self.check(1, OLD_CHECK, "--check")
        for modified in (original.replace(",800.0,", ",899.0,", 1), original[:original.rfind("\n", 0, -1)]):
            source.write_text(modified, encoding="utf-8")
            self.check(1, GEN, "--check")
        self.assertEqual(compiled, data.read_bytes())
        # Duplicated class names preserve last-wins registration order.
        lines = original.splitlines()
        lines.append(lines[1].replace(",800.0,", ",777.0,", 1))
        source.write_text("\n".join(lines) + "\n", encoding="utf-8")
        self.check(0, GEN)
        self.check(0, OLD_CHECK, "--check")
        lines[1], lines[-1] = lines[-1], lines[1]
        source.write_text("\n".join(lines) + "\n", encoding="utf-8")
        self.check(1, OLD_CHECK, "--check")
        self.check(0, GEN)
        data.write_text(data.read_text(encoding="utf-8") + "// stale\n", encoding="utf-8")
        self.check(1, GEN, "--check")

    def test_settings(self):
        self.check(0, CONFIG)
        header = self.root / HEADER
        original = header.read_text(encoding="utf-8")
        for old, new, diagnostic in (
            ("= Sections.BuildingBehavior.SpacingIncrement;", "= 0.5f;", "SpacingIncrement"),
            ("= Sections.HUD.HUDPositionX;", "= Sections.HUD.HUDPositionY;", "HUDPositionX"),
            ("float HUDScale{};", "int32 HUDScale{};", "HUDScale"),
        ):
            self.assertIn(old, original)
            header.write_text(original.replace(old, new, 1), encoding="utf-8")
            self.assertIn(diagnostic, self.check(1, CONFIG))
        header.write_text(original, encoding="utf-8")
        cooked = self.root / "SmartFoundations.cfg"
        cooked.write_text(json.dumps({"HUD": {"bShowHUD": True}}), encoding="utf-8")
        self.assertIn("packaged settings sections", self.check(1, CONFIG, "--fresh-packaged-config", cooked))


if __name__ == "__main__":
    unittest.main()
