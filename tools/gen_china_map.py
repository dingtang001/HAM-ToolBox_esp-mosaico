#!/usr/bin/env python3
"""Generate compact China province boundary polylines for the FMO popup map."""
from __future__ import annotations

import json
import math
import pathlib
import sys


def rdp(points: list[tuple[float, float]], eps: float) -> list[tuple[float, float]]:
    if len(points) < 3:
        return points
    ax, ay = points[0]
    bx, by = points[-1]
    dx = bx - ax
    dy = by - ay
    d2 = dx * dx + dy * dy
    best = -1
    best_dist = eps * eps
    for i in range(1, len(points) - 1):
        px = points[i][0] - ax
        py = points[i][1] - ay
        if d2 == 0.0:
            dist = px * px + py * py
        else:
            t = max(0.0, min(1.0, (px * dx + py * dy) / d2))
            dist = (px - t * dx) ** 2 + (py - t * dy) ** 2
        if dist > best_dist:
            best_dist = dist
            best = i
    if best < 0:
        return [points[0], points[-1]]
    return rdp(points[: best + 1], eps)[:-1] + rdp(points[best:], eps)


def main() -> int:
    if len(sys.argv) != 2:
        raise SystemExit("usage: gen_china_map.py <china_provinces.json>")
    source = pathlib.Path(sys.argv[1])
    project = pathlib.Path(__file__).resolve().parents[1]
    target = project / "components" / "app_ham" / "fmo_china_map.c"
    data = json.loads(source.read_text(encoding="utf-8"))
    rings: list[list[tuple[int, int]]] = []
    for feature in data["features"]:
        geometry = feature["geometry"]
        polygons = (
            geometry["coordinates"]
            if geometry["type"] == "MultiPolygon"
            else [geometry["coordinates"]]
        )
        for polygon in polygons:
            for ring in polygon:
                points = [(float(p[0]), float(p[1])) for p in ring]
                if not points:
                    continue
                xs = [p[0] for p in points]
                ys = [p[1] for p in points]
                if max(ys) < 17.8:
                    continue
                if max(xs) - min(xs) < 0.12 and max(ys) - min(ys) < 0.12:
                    continue
                simplified = rdp(points, 0.10)
                quantized: list[tuple[int, int]] = []
                for lon, lat in simplified:
                    pair = (int(round(lon * 100)), int(round(lat * 100)))
                    if not quantized or quantized[-1] != pair:
                        quantized.append(pair)
                if len(quantized) > 1 and quantized[0] == quantized[-1]:
                    quantized.pop()
                if len(quantized) >= 4:
                    rings.append(quantized)
    points: list[tuple[int, int]] = []
    offsets: list[tuple[int, int]] = []
    for ring in rings:
        offsets.append((len(points), len(ring)))
        points.extend(ring)
    lines = [
        "// Generated from DataV China province GeoJSON, RDP tolerance 0.10 deg.",
        '#include "fmo_china_map.h"',
        "",
        "const int16_t fmo_china_map_points[] = {",
    ]
    for i in range(0, len(points), 8):
        chunk = points[i : i + 8]
        values: list[str] = []
        for lon, lat in chunk:
            values.extend((str(lon), str(lat)))
        lines.append("    " + ", ".join(values) + ",")
    lines.extend(
        [
            "};",
            "",
            "const int16_t fmo_china_map_min_lon = "
            f"{min(p[0] for p in points)};",
            "const int16_t fmo_china_map_max_lon = "
            f"{max(p[0] for p in points)};",
            "const int16_t fmo_china_map_min_lat = "
            f"{min(p[1] for p in points)};",
            "const int16_t fmo_china_map_max_lat = "
            f"{max(p[1] for p in points)};",
            "",
            "const fmo_china_map_ring_t fmo_china_map_rings[] = {",
        ]
    )
    for offset, count in offsets:
        lines.append(f"    {{ {offset}, {count} }},")
    lines.extend(
        [
            "};",
            "",
            "const unsigned fmo_china_map_ring_count = "
            "sizeof(fmo_china_map_rings) / sizeof(fmo_china_map_rings[0]);",
            "",
        ]
    )
    target.write_text("\n".join(lines), encoding="utf-8")
    print(f"{len(rings)} rings, {len(points)} points -> {target}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
