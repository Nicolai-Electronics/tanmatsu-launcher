#!/usr/bin/env python3
"""Convert a flat-colored SVG logo into pre-triangulated C data drawn with pax_simple_tri.

The SVG may only contain <path> elements with a solid fill (no transforms, strokes or gradients), as
produced by tracing a bitmap in Inkscape. Paths are filled with the nonzero rule and painted in document
order. The logo is converted for one target height in pixels: curves are flattened, specks smaller than a
pixel are dropped and outlines are simplified at that size, so it should match the size the logo is drawn at.

Requires shapely >= 2.1. The output is formatted with clang-format when it is installed.

Usage: svg_to_pax_logo.py INPUT.svg HEIGHT_PX NAME OUTPUT_DIR
"""

import argparse
import math
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET

import shapely
from shapely.geometry import MultiPolygon, Polygon
from shapely.strtree import STRtree

SVG_NS = "{http://www.w3.org/2000/svg}"
SUBPIXELS = 16  # Coordinates are stored in 1/16 pixel at the target height
FLATTEN_TOLERANCE = 0.1  # Pixels
SIMPLIFY_TOLERANCE = 0.25  # Pixels
MIN_AREA = 1.0  # Square pixels; smaller polygons and holes are dropped
OPEN_RADIUS = 0.4  # Pixels; parts narrower than twice this are dropped (tracing leaves hairlines along edges)

TOKEN_RE = re.compile(r"[MmLlHhVvCcZz]|[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?")


def parse_path(d):
    """Return the subpaths of an SVG path, each a list of ("M" or "L", point) and ("C", p1, p2, p3) segments."""
    tokens = TOKEN_RE.findall(d)
    subpaths = []
    current = []
    pos = (0.0, 0.0)
    start = (0.0, 0.0)
    cmd = None
    i = 0

    def num():
        nonlocal i
        value = float(tokens[i])
        i += 1
        return value

    while i < len(tokens):
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
            if cmd in "Zz":
                if current:
                    subpaths.append(current)
                current = []
                pos = start
                continue
        elif cmd is None:
            raise ValueError("path data does not start with a command")

        rel = cmd.islower()
        c = cmd.upper()
        ox, oy = pos if rel else (0.0, 0.0)
        if c == "M":
            if current:
                subpaths.append(current)
            pos = (ox + num(), oy + num())
            start = pos
            current = [("M", pos)]
            cmd = "l" if rel else "L"  # Further pairs are implicit line-tos
        elif c == "L":
            pos = (ox + num(), oy + num())
            current.append(("L", pos))
        elif c == "H":
            pos = ((pos[0] if rel else 0.0) + num(), pos[1])
            current.append(("L", pos))
        elif c == "V":
            pos = (pos[0], (pos[1] if rel else 0.0) + num())
            current.append(("L", pos))
        elif c == "C":
            p1 = (ox + num(), oy + num())
            p2 = (ox + num(), oy + num())
            pos = (ox + num(), oy + num())
            current.append(("C", p1, p2, pos))
        else:
            raise ValueError(f"unsupported path command {cmd}")
    if current:
        subpaths.append(current)
    return subpaths


def flatten(subpath, scale):
    """Flatten one subpath into a polyline in target pixels."""
    points = []
    for segment in subpath:
        if segment[0] in "ML":
            points.append(segment[1])
        else:
            p0 = points[-1]
            _, p1, p2, p3 = segment
            length = (math.dist(p0, p1) + math.dist(p1, p2) + math.dist(p2, p3)) * scale
            steps = max(1, math.ceil(math.sqrt(length / FLATTEN_TOLERANCE) / 2))
            for step in range(1, steps + 1):
                t = step / steps
                u = 1 - t
                points.append(
                    (
                        u * u * u * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t * t * t * p3[0],
                        u * u * u * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t * t * t * p3[1],
                    )
                )
    return [(x * scale, y * scale) for x, y in points]


def fill_nonzero(rings):
    """Combine closed rings with the nonzero fill rule, assuming rings do not cross each other."""
    polygons = []
    for ring in rings:
        if len(ring) < 3:
            continue
        polygon = Polygon(ring)
        signed_area = shapely.area(polygon) if polygon.exterior.is_ccw else -shapely.area(polygon)
        polygon = shapely.make_valid(polygon)
        if polygon.area > 0:
            polygons.append((polygon, 1 if signed_area > 0 else -1))

    # Nesting: the parent of a ring is the smallest ring that contains it
    tree = STRtree([p for p, _ in polygons])
    parents = []
    for index, (polygon, _) in enumerate(polygons):
        point = polygon.representative_point()
        best = None
        for candidate in tree.query(point, predicate="within"):
            if candidate == index or polygons[candidate][0].area <= polygon.area:
                continue
            if best is None or polygons[candidate][0].area < polygons[best][0].area:
                best = candidate
        parents.append(best)

    def winding(index):
        total = 0
        while index is not None:
            total += polygons[index][1]
            index = parents[index]
        return total

    children = [[] for _ in polygons]
    for index, parent in enumerate(parents):
        if parent is not None:
            children[parent].append(index)

    filled = []
    for index, (polygon, _) in enumerate(polygons):
        if winding(index) == 0:
            continue
        holes = [polygons[child][0] for child in children[index]]
        filled.append(polygon.difference(shapely.union_all(holes)) if holes else polygon)
    return shapely.union_all(filled)


def clean(geometry):
    """Drop hairlines, specks and tiny holes, simplify and snap to the storage grid."""
    geometry = geometry.buffer(-OPEN_RADIUS, join_style="mitre", mitre_limit=2).buffer(
        OPEN_RADIUS, join_style="mitre", mitre_limit=2
    )
    result = []
    for polygon in getattr(geometry, "geoms", [geometry]):
        if not isinstance(polygon, Polygon) or polygon.area < MIN_AREA:
            continue
        holes = [h for h in polygon.interiors if Polygon(h).area >= MIN_AREA]
        polygon = Polygon(polygon.exterior, holes).simplify(SIMPLIFY_TOLERANCE, preserve_topology=True)
        polygon = shapely.set_precision(polygon, 1 / SUBPIXELS)
        result.extend(
            p for p in getattr(polygon, "geoms", [polygon]) if isinstance(p, Polygon) and p.area >= MIN_AREA
        )
    return MultiPolygon(result)


def parse_fill(style):
    match = re.search(r"fill:#([0-9a-fA-F]{6})", style or "")
    if not match:
        raise ValueError(f"path without a solid fill: {style}")
    return int(match.group(1), 16)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input")
    parser.add_argument("height", type=float, help="height in pixels the logo is drawn at")
    parser.add_argument("name", help="C identifier and file name, e.g. mch2022_logo")
    parser.add_argument("output_dir")
    args = parser.parse_args()

    root = ET.parse(args.input).getroot()
    view_box = [float(v) for v in root.get("viewBox").split()]
    scale = args.height / view_box[3]
    width = view_box[2] * scale

    vertices = []
    vertex_index = {}
    triangles = []
    layers = []
    for path in root.iter(SVG_NS + "path"):
        if path.get("transform"):
            raise ValueError("path transforms are not supported")
        color = parse_fill(path.get("style"))
        rings = [
            [(x - view_box[0] * scale, y - view_box[1] * scale) for x, y in flatten(s, scale)]
            for s in parse_path(path.get("d"))
        ]
        geometry = clean(fill_nonzero(rings))
        first = len(triangles)
        for triangle in shapely.constrained_delaunay_triangles(geometry).geoms:
            corners = list(triangle.exterior.coords)[:3]
            indices = []
            for x, y in corners:
                key = (round(x * SUBPIXELS), round(y * SUBPIXELS))
                if key not in vertex_index:
                    vertex_index[key] = len(vertices)
                    vertices.append(key)
                indices.append(vertex_index[key])
            if len(set(indices)) == 3:
                triangles.append(indices)
        layers.append((color, first, len(triangles) - first))
        print(f"#{color:06x}: {len(triangles) - first} triangles", file=sys.stderr)

    if len(vertices) > 0xFFFF or len(triangles) > 0xFFFF:
        raise ValueError("too many vertices or triangles for 16-bit indices")
    data_size = len(vertices) * 4 + len(triangles) * 6 + len(layers) * 8
    print(f"{len(vertices)} vertices, {len(triangles)} triangles, {data_size} bytes", file=sys.stderr)

    name = args.name
    upper = name.upper()
    banner = f"// Generated by tools/svg_to_pax_logo.py {args.input} {args.height:g} {name}, do not edit\n\n"
    with open(f"{args.output_dir}/{name}.h", "w") as header:
        header.write(
            f"{banner}"
            f"#pragma once\n\n"
            f'#include "pax_types.h"\n\n'
            f"#define {upper}_WIDTH  {math.ceil(width)}\n"
            f"#define {upper}_HEIGHT {math.ceil(args.height)}\n\n"
            f"void {name}_draw(pax_buf_t* buf, float x, float y, float scale);\n"
        )
    with open(f"{args.output_dir}/{name}.c", "w") as source:
        source.write(
            f"{banner}"
            f'#include "{name}.h"\n'
            f"#include <stdint.h>\n"
            f'#include "pax_gfx.h"\n\n'
            f"static const uint16_t vertices[][2] = {{\n"
        )
        for row in range(0, len(vertices), 8):
            source.write("    " + " ".join(f"{{{x}, {y}}}," for x, y in vertices[row : row + 8]) + "\n")
        source.write("};\n\nstatic const uint16_t triangles[][3] = {\n")
        for row in range(0, len(triangles), 6):
            source.write("    " + " ".join(f"{{{a}, {b}, {c}}}," for a, b, c in triangles[row : row + 6]) + "\n")
        source.write(
            "};\n\nstatic const struct {\n    pax_col_t color;\n    uint16_t  first;\n    uint16_t  count;\n"
            "} layers[] = {\n"
        )
        for color, first, count in layers:
            source.write(f"    {{0xFF{color:06X}, {first}, {count}}},\n")
        source.write(
            f"}};\n\n"
            f"void {name}_draw(pax_buf_t* buf, float x, float y, float scale) {{\n"
            f"    scale /= {SUBPIXELS}.0f;\n"
            f"    for (size_t layer = 0; layer < sizeof(layers) / sizeof(layers[0]); layer++) {{\n"
            f"        for (size_t i = layers[layer].first; i < layers[layer].first + layers[layer].count; i++) {{\n"
            f"            const uint16_t* a = vertices[triangles[i][0]];\n"
            f"            const uint16_t* b = vertices[triangles[i][1]];\n"
            f"            const uint16_t* c = vertices[triangles[i][2]];\n"
            f"            pax_simple_tri(buf, layers[layer].color, x + a[0] * scale, y + a[1] * scale, "
            f"x + b[0] * scale,\n"
            f"                           y + b[1] * scale, x + c[0] * scale, y + c[1] * scale);\n"
            f"        }}\n"
            f"    }}\n"
            f"}}\n"
        )
    if shutil.which("clang-format"):
        subprocess.run(
            ["clang-format", "-i", f"{args.output_dir}/{name}.h", f"{args.output_dir}/{name}.c"], check=True
        )


if __name__ == "__main__":
    main()
