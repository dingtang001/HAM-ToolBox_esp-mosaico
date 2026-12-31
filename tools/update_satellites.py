#!/usr/bin/env python3
"""Download CelesTrak active GP data and rebuild the curated HSAT fallback."""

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
    parser.add_argument("--ids-file", type=Path,
                        help="Override the curated NORAD-ID allowlist")
    args = parser.parse_args()
    import_args = [
        "python", "tools/import_satellite_catalog.py",
    ]
    if args.ids_file:
        import_args += ["--ids-file", str(args.ids_file)]
    if args.input:
        subprocess.run(
            import_args + [str(args.input)],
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
            import_args + [str(target)],
            check=True,
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
