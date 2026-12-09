"""Exercise the pre-build input asset check in a disposable plugin."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


CHECK = Path(__file__).resolve().parents[1] / "check_input_assets.py"


class InputAssetTests(unittest.TestCase):
    def test_new_binding_needs_its_own_package(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "Source/Bindings.cpp"
            source.parent.mkdir()
            inputs = root / "Content/SmartFoundations/Input"
            action = inputs / "Actions/IA_ClearSpacing.uasset"
            context = inputs / "Contexts/MC_Build.uasset"
            action.parent.mkdir(parents=True)
            context.parent.mkdir()
            context.touch()
            source.write_text(
                'LoadIA(TEXT("/SmartFoundations/SmartFoundations/Input/Actions/IA_ClearSpacing.IA_ClearSpacing"));\n'
                'LoadContext(TEXT("/SmartFoundations/SmartFoundations/Input/Contexts/MC_Build.MC_Build"));\n',
                encoding="utf-8",
            )

            def run():
                return subprocess.run([sys.executable, CHECK, "--root", root], capture_output=True, text=True)

            missing = run()
            self.assertEqual(missing.returncode, 1)
            self.assertIn(action.name, missing.stderr)
            self.assertIn("Source/Bindings.cpp", missing.stderr)
            self.assertNotIn(context.name, missing.stderr)
            wrong_case = action.with_name("IA_clearspacing.uasset")
            wrong_case.touch()
            self.assertEqual(run().returncode, 1)
            wrong_case.unlink()
            action.touch()
            present = run()
            self.assertEqual(present.returncode, 0, present.stderr)
            self.assertIn("2 referenced", present.stdout)


if __name__ == "__main__":
    unittest.main()
