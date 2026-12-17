#!/usr/bin/env python3
"""Check that the built Flutter icon font covers every Material icon in app/lib.

Usage: python3 tools/check_material_icons.py --flutter-root /path/to/flutter
No Flutter tool or graphical test is run. A failure means the cached icon font
must be regenerated before distributing the bundle.
"""

import argparse
import os
import re
import struct
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_BUNDLE = ROOT / "app/build/linux/x64/release/bundle/data/flutter_assets/fonts/MaterialIcons-Regular.otf"


def codepoints(data):
    u16 = lambda at: struct.unpack_from(">H", data, at)[0]
    u32 = lambda at: struct.unpack_from(">I", data, at)[0]
    cmap = next((u32(12 + 16 * i + 8) for i in range(u16(4))
                 if data[12 + 16 * i:16 + 16 * i] == b"cmap"), None)
    if cmap is None:
        raise ValueError("Material icon font has no cmap table")
    result = set()
    for i in range(u16(cmap + 2)):
        table = cmap + u32(cmap + 8 + 8 * i)
        kind = u16(table)
        if kind == 4:
            segments = u16(table + 6) // 2
            for j in range(segments):
                end = u16(table + 14 + 2 * j)
                start = u16(table + 16 + 2 * segments + 2 * j)
                if start != 0xFFFF:
                    result.update(range(start, end + 1))
        elif kind == 12:
            for j in range(u32(table + 12)):
                group = table + 16 + 12 * j
                result.update(range(u32(group), u32(group + 4) + 1))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--flutter-root", type=Path,
                        default=Path(os.environ.get("FLUTTER_ROOT", "/home/vahid/flutter")))
    parser.add_argument("--bundle-font", type=Path, default=DEFAULT_BUNDLE)
    args = parser.parse_args()
    definitions = (args.flutter_root / "packages/flutter/lib/src/material/icons.dart").read_text()
    used = {name for file in (ROOT / "app/lib").rglob("*.dart")
            for name in re.findall(r"Icons\.([a-z0-9_]+)", file.read_text())}
    available = codepoints(args.bundle_font.read_bytes())
    missing = []
    for name in sorted(used):
        found = re.search(r"static const IconData " + re.escape(name)
                          + r" = IconData\(\s*0x([0-9a-f]+)", definitions)
        if not found:
            missing.append(f"Icons.{name} (absent from installed SDK)")
        elif int(found.group(1), 16) not in available:
            missing.append(f"Icons.{name}")
    print(f"Checked {len(used)} Material icons against {args.bundle_font}")
    if missing:
        print("Missing glyphs: " + ", ".join(missing))
        return 1
    print("All icons have bundled glyphs")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
