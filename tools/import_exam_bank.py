#!/usr/bin/env python3
"""Convert the public CRAC 2025 CSV bank into compact UTF-8 records."""

from __future__ import annotations

import argparse
import csv
from pathlib import Path


FIELDS = ("J", "P", "I", "Q", "T", "A", "B", "C", "D")


def clean(value: str) -> str:
    return " ".join(value.replace("\t", " ").splitlines()).strip()


def convert(source: Path, target: Path) -> int:
    count = 0
    with source.open("r", encoding="utf-8-sig", newline="") as handle:
        reader = csv.DictReader(handle)
        missing = [name for name in FIELDS if name not in (reader.fieldnames or [])]
        if missing:
            raise ValueError(f"{source}: missing columns {missing}")
        lines = []
        for row in reader:
            values = [clean(row[name]) for name in FIELDS]
            if not values[2] or not values[3] or not values[4]:
                continue
            lines.append("\t".join(values))
            count += 1
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    return count


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("source_dir", type=Path)
    parser.add_argument("--output", type=Path, default=Path("components/app_core/data"))
    args = parser.parse_args()
    total = 0
    for cls in ("a", "b", "c"):
        count = convert(args.source_dir / f"class_{cls}.csv", args.output / f"exam_{cls}.dat")
        print(f"class {cls.upper()}: {count} questions")
        total += count
    print(f"total records: {total}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
