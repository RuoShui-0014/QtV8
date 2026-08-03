#!/usr/bin/env python3
"""
Batch interface code generator for QtV8.

Reads all *.json files in the interface directory and generates
corresponding V8 binding C++ header and source files.

Usage:
    python src/core/tools/code_gen/gen_all.py [--dry-run] [--output-dir <dir>]

When --output-dir is specified, generated files are placed there
and v8_ includes use bare filenames for build-directory resolution.
"""

import argparse
import json as json_mod
import sys
from pathlib import Path

# Add the codegen directory to sys.path to import gen_interface
sys.path.insert(0, str(Path(__file__).resolve().parent))

from gen_interface import InterfaceDef, generate_v8_header, generate_v8_cpp, to_snake_case


def main():
    parser = argparse.ArgumentParser(
        description="Batch generate V8 bridge code from all src/core/**.json"
    )
    parser.add_argument("--dry-run", action="store_true",
                        help="Print generated code without writing files")
    parser.add_argument("--output-dir", "-o",
                        help="Output directory (default: next to JSON files)")
    args = parser.parse_args()

    script_dir = Path(__file__).resolve().parent
    project_root = script_dir.parent.parent
    interface_dir = project_root / "src" / "interface"

    json_files = sorted(interface_dir.glob("*.json"))

    if not json_files:
        print("No .json interface definition files found.")
        return

    for json_path in json_files:
        with open(json_path, "r", encoding="utf-8") as f:
            data = json_mod.load(f)

        defn = InterfaceDef(data)

        if args.output_dir:
            out_dir = Path(args.output_dir).resolve()
            v8_include_prefix = ""
        else:
            out_dir = json_path.parent
            v8_include_prefix = "src/core/"

        header_code = generate_v8_header(defn, v8_include_prefix)
        cpp_code = generate_v8_cpp(defn, v8_include_prefix)

        h_path = out_dir / f"v8_{to_snake_case(defn.name)}.h"
        cpp_path = out_dir / f"v8_{to_snake_case(defn.name)}.cpp"

        if args.dry_run:
            print(f"[DRY-RUN] Would generate: {h_path}")
            print(f"[DRY-RUN] Would generate: {cpp_path}")
        else:
            out_dir.mkdir(parents=True, exist_ok=True)
            h_path.write_text(header_code, encoding="utf-8")
            cpp_path.write_text(cpp_code, encoding="utf-8")
            print(f"Generated: {h_path}")
            print(f"Generated: {cpp_path}")


if __name__ == "__main__":
    main()
