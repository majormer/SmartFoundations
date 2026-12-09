"""Check native Smart input package references against the authored Content tree."""
import argparse
from pathlib import Path
import re
import sys


MOUNT = "/SmartFoundations/"
# Literal long package and object paths. Formatted HUD lookups are exercised in Editor.
REFERENCE = re.compile(r'"(/SmartFoundations/SmartFoundations/Input/[\w/]+)(?:\.\w+)?"')


def check(root):
    content = root / "Content"
    asset_dir = content / "SmartFoundations/Input"
    # Compare relative names as strings so a Windows checkout also catches a case mismatch.
    packages = {asset.relative_to(content).as_posix() for asset in asset_dir.rglob("*.uasset")}
    references = {}
    for source in (root / "Source").rglob("*"):
        if source.suffix not in {".cpp", ".h", ".inl"}:
            continue
        for match in REFERENCE.finditer(source.read_text(encoding="utf-8-sig")):
            package = match.group(1).removeprefix(MOUNT) + ".uasset"
            references.setdefault(package, set()).add(source.relative_to(root).as_posix())
    if not references:
        print("No native Smart input references found.", file=sys.stderr)
        return 1
    missing = sorted(references.keys() - packages)
    for package in missing:
        callers = ", ".join(sorted(references[package]))
        print(f"Missing Content/{package} (referenced by {callers})", file=sys.stderr)
    if missing:
        return 1
    print(f"Verified {len(references)} referenced input action and context packages.")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    sys.exit(check(parser.parse_args().root))
