#!/usr/bin/env python3
"""Build the compact amateur-radio satellite catalog from CelesTrak GP CSV."""

from __future__ import annotations

import argparse
import csv
import struct
from datetime import datetime, timezone
from pathlib import Path


MAGIC = b"HSAT"
VERSION = 2
HEADER = struct.Struct("<4sII")
RECORD = struct.Struct("<Iqffffff28s")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("csv_file", type=Path)
    parser.add_argument("--output", type=Path,
                        default=Path("components/app_core/data/satellites.bin"))
    parser.add_argument(
        "--ids-file",
        type=Path,
        default=Path(__file__).resolve().parents[1] /
        "components/app_core/data/amateur_satellites.txt",
        help="Curated NORAD-ID allowlist used to filter the GP CSV",
    )
    args = parser.parse_args()
    allowed: set[int] = set()
    with args.ids_file.open("r", encoding="utf-8") as handle:
        for line in handle:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            try:
                allowed.add(int(line.split()[0]))
            except (ValueError, IndexError):
                continue
    if not allowed:
        raise SystemExit(f"no NORAD IDs found in {args.ids_file}")
    rows = []
    seen: set[int] = set()
    with args.csv_file.open("r", encoding="utf-8-sig", newline="") as handle:
        for row in csv.DictReader(handle):
            try:
                norad = int(row["NORAD_CAT_ID"])
                if norad not in allowed:
                    continue
                epoch = datetime.fromisoformat(row["EPOCH"]).replace(tzinfo=timezone.utc)
                name = row["OBJECT_NAME"].encode("ascii", "replace")[:28].ljust(28, b"\0")
                record = RECORD.pack(
                    norad,
                    int(epoch.timestamp()),
                    float(row["MEAN_MOTION"]),
                    float(row["ECCENTRICITY"]),
                    float(row["INCLINATION"]),
                    float(row["RA_OF_ASC_NODE"]),
                    float(row["ARG_OF_PERICENTER"]),
                    float(row["MEAN_ANOMALY"]),
                    name,
                )
            except (ValueError, KeyError):
                continue
            rows.append(record)
            seen.add(norad)
    rows.sort(key=lambda item: struct.unpack_from("<I", item, 0)[0])
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("wb") as handle:
        handle.write(HEADER.pack(MAGIC, VERSION, len(rows)))
        handle.writelines(rows)
    missing = sorted(allowed - seen)
    if missing:
        print("not present in active GP input: " + ", ".join(map(str, missing)))
    print(f"wrote {len(rows)} curated satellites, "
          f"{args.output.stat().st_size} bytes")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
