#!/usr/bin/env python3
"""Copy the title update and the add-on packages off Saints Row: The Third, The Full Package, Disc 2.

Writes title_update.bin and DLC/<package> into local/disc. The app needs title_update.bin next to
the disc image and installs every file it finds in DLC. They are game data: keep them private.
"""

import argparse
import json
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_disc import DiscImage, verify

PROJECT = Path(__file__).resolve().parents[1]
CHUNK = 8 * 1024 * 1024


def read_package_file(package: Path, name: str) -> bytes:
    """Read a file from the root folder of a read-only (LIVE or PIRS) content package."""
    data = package.read_bytes()
    if data[:4] not in (b"LIVE", b"PIRS"):
        raise ValueError(f"{package.name} is not a content package")
    start = (struct.unpack_from(">I", data, 0x340)[0] + 0xFFF) & ~0xFFF

    def offset(block: int) -> int:
        place, group = block, 170
        for _ in range(3):
            place += (block + group) // group
            if block < group:
                break
            group *= 170
        return start + place * 0x1000

    def following(block: int) -> int:
        at = offset(block // 170 * 170) - 0x1000 + block % 170 * 0x18 + 0x15
        return int.from_bytes(data[at:at + 3], "big")

    table = int.from_bytes(data[0x37E:0x381], "little")
    for _ in range(struct.unpack_from("<H", data, 0x37C)[0]):
        for at in range(offset(table), offset(table) + 0x1000, 0x40):
            length = data[at + 0x28] & 0x3F
            if length and data[at:at + length].decode("latin-1").lower() == name.lower():
                size = struct.unpack_from(">I", data, at + 0x34)[0]
                block, out = int.from_bytes(data[at + 0x2F:at + 0x32], "little"), bytearray()
                while len(out) < size:
                    if block == 0xFFFFFF:
                        raise ValueError(f"{package.name}: {name} is cut short")
                    out += data[offset(block):offset(block) + min(0x1000, size - len(out))]
                    block = following(block)
                return bytes(out)
        table = following(table)
    raise ValueError(f"{package.name} has no {name}")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("disc2", type=Path, help="the Disc 2 ISO")
    parser.add_argument("--out", type=Path, default=PROJECT / "local" / "disc")
    args = parser.parse_args()

    try:
        manifest = json.loads((PROJECT / "disc-manifest.json").read_text(encoding="utf-8"))
        if verify(args.disc2, manifest) != 2:
            raise ValueError("this is not Disc 2")
        (args.out / "DLC").mkdir(mode=0o700, parents=True, exist_ok=True)
        with args.disc2.open("rb") as stream:
            image = DiscImage(stream, args.disc2.stat().st_size)
            for path, size in manifest["discs"]["2"]["required_files"].items():
                entry = image.find_file(path)
                target = args.out / ("DLC" if "/" in path else ".") / Path(path).name
                if target.is_file() and target.stat().st_size == size:
                    print(f"kept   {target.name}")
                    continue
                partial = target.with_suffix(".partial")
                with partial.open("wb") as output:
                    end = entry.offset + entry.length
                    for at in range(entry.offset, end, CHUNK):
                        output.write(image.read(at, min(CHUNK, end - at)))
                partial.replace(target)
                print(f"copied {target.name} ({size:,} bytes)")
    except (OSError, ValueError, KeyError) as exc:
        parser.exit(1, f"FAIL: {exc}\n")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
