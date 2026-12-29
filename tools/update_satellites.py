#!/usr/bin/env python3
"""Download CelesTrak active CSV and rebuild the embedded HSAT fallback."""

from __future__ import annotations

import argparse
import subprocess
import tempfile
from pathlib import Path


SOURCE = "https://celestrak.org/NORAD/elements/gp.php?GROUP=active&FORMAT=csv"


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", type=Path,
                        help="Use an existing active CSV instead of downloading")
    args = parser.parse_args()
    if args.input:
        subprocess.run(
            ["python", "tools/import_satellite_catalog.py", str(args.input)],
            check=True,
        )
        return 0
    with tempfile.TemporaryDirectory(prefix="ham-sat-") as temp:
        target = Path(temp) / "active.csv"
        subprocess.run(
            ["curl", "-L", "--fail", "--silent", "--show-error", "--max-time", "120",
             "-A", "Mozilla/5.0", "-e", "https://celestrak.org/", "-o", str(target), SOURCE],
            check=True,
        )
        subprocess.run(
            ["python", "tools/import_satellite_catalog.py", str(target)],
            check=True,
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
