"""
T3: Generate SFBuildableSizeRegistry_Data.cpp from Content/Data/BuildableSizes.csv.

The CSV (Content/Data/BuildableSizes.csv) is the canonical, human-editable source of building
size profiles. This script regenerates the single compiled data file that feeds the registry, so
edits are made in ONE plain-text file and applied by re-running this script + rebuilding.

This replaces the 14 hand-maintained SFBuildableSizeRegistry_*.cpp files: same RegisterProfile
calls, one generated file, one editable CSV. Compiled-in (not runtime-loaded), so it always
packages and carries zero parse/staging risk.

Usage:  python scripts/gen_size_registry.py [--check]
"""
import argparse
import csv
import math
import os
from pathlib import Path
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "Content", "Data", "BuildableSizes.csv")
OUT_PATH = os.path.join(REPO, "Source", "SmartFoundations", "Private", "Data",
                        "SFBuildableSizeRegistry_Data.cpp")


def cpp_float(s):
    """Render a CSV numeric cell as a C++ float literal (800 -> 800.0f)."""
    f = float(s)
    if not math.isfinite(f):
        raise ValueError(f"invalid non-finite coordinate: {s}")
    return f"{int(f)}.0f" if f.is_integer() else f"{f!r}f"


def esc(s):
    return s.replace("\\", "\\\\").replace('"', '\\"')


def render(rows):
    lines = []
    lines.append("// Copyright (c) 2025-present Finalomega. All rights reserved. See LICENSE.md.")
    lines.append("")
    lines.append("// SFBuildableSizeRegistry_Data.cpp")
    lines.append("//")
    lines.append("// GENERATED FILE - DO NOT EDIT BY HAND.")
    lines.append("// Source of truth: Content/Data/BuildableSizes.csv")
    lines.append("// Regenerate with: python scripts/gen_size_registry.py")
    lines.append("//")
    lines.append("// Replaces the former 14 SFBuildableSizeRegistry_*.cpp files. The CSV is the single")
    lines.append("// human-editable size table; this file is compiled in (no runtime/packaging risk).")
    lines.append("")
    lines.append('#include "SFBuildableSizeRegistry.h"')
    lines.append("")
    lines.append("extern FString CurrentSourceFile;")
    lines.append("")
    lines.append("void USFBuildableSizeRegistry::RegisterDefaultProfiles()")
    lines.append("{")
    lines.append('\tCurrentSourceFile = TEXT("BuildableSizes.csv");')
    lines.append("")

    for r in rows:
        name = esc(r["ClassName"].strip())
        if not name or any(r[key].strip() not in {"0", "1"} for key in ("SwapXYOnRotation", "SupportsScaling", "Validated")):
            raise ValueError(f"expected a class name and 0/1 flags on CSV record {r!r}")
        if name == "Build_PipelineSupport_C":
            lines.extend([
                '\t// #291/#292/#293 (Torkeug): pipeline supports scale like their conveyor-pole analogs',
                '\t// (Build_ConveyorPole_C / Build_ConveyorPoleWall_C). Scaling/grid placement only - pipe',
                '\t// auto-connect between scaled supports (full Stackable parity) is a tracked follow-up,',
                '\t// the same split #354 made for conveyor poles. Dims mirror the family siblings.',
            ])
        sx, sy, sz = cpp_float(r["SizeX"]), cpp_float(r["SizeY"]), cpp_float(r["SizeZ"])
        swap = "true" if r["SwapXYOnRotation"].strip() == "1" else "false"
        scaling = "true" if r["SupportsScaling"].strip() == "1" else "false"
        validated = "true" if r["Validated"].strip() == "1" else "false"
        ax, ay, az = cpp_float(r["AnchorX"]), cpp_float(r["AnchorY"]), cpp_float(r["AnchorZ"])
        anchor_zero = (float(r["AnchorX"]) == 0 and float(r["AnchorY"]) == 0 and float(r["AnchorZ"]) == 0)

        # RegisterProfile(ClassName, Size, bSwapOnRotation, bSupportsScaling, Inheritance, bValidated, AnchorOffset)
        if anchor_zero:
            lines.append('\tRegisterProfile(TEXT("%s"), FVector(%s, %s, %s), %s, %s, TEXT(""), %s);'
                         % (name, sx, sy, sz, swap, scaling, validated))
        else:
            lines.append('\tRegisterProfile(TEXT("%s"), FVector(%s, %s, %s), %s, %s, TEXT(""), %s, FVector(%s, %s, %s));'
                         % (name, sx, sy, sz, swap, scaling, validated, ax, ay, az))

    lines.append("}")
    lines.append("")

    return "\n".join(lines)


def main(args=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare the generated C++ with the CSV without writing files")
    options = parser.parse_args(args)
    try:
        with open(CSV_PATH, newline="", encoding="utf-8") as stream:
            rows = list(csv.DictReader(stream))
        if not rows:
            raise ValueError("no building profiles in the CSV")
        expected = render(rows)
        if options.check:
            if Path(OUT_PATH).read_text(encoding="utf-8") != expected:
                raise ValueError("stale SFBuildableSizeRegistry_Data.cpp; run python scripts/gen_size_registry.py")
        else:
            with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as output:
                output.write(expected)
    except (OSError, ValueError, KeyError, AttributeError, csv.Error) as problem:
        print(f"Registry verification failed: {problem}", file=sys.stderr)
        return 1
    print(f"{'Verified' if options.check else 'Generated'} {len(rows)} size profiles from BuildableSizes.csv")
    return 0


if __name__ == "__main__":
    sys.exit(main())
