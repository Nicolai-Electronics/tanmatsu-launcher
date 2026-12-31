#!/usr/bin/env python3
"""Rasterize a flat-colored SVG logo into a PNG that only uses the logo's own colors.

Every pixel gets the fill color that covers most of it, or stays transparent where the background does: no
blended edge colors that a palette would turn into the wrong color, and the hairlines and specks of a traced
bitmap disappear. Each <path> is rendered alone with rsvg-convert to measure its coverage, and paths are
painted in document order. The result is the input for tools/png_to_pax_logo.py.

Requires rsvg-convert and Pillow.

Usage: svg_to_png_logo.py INPUT.svg HEIGHT_PX OUTPUT.png
"""

import argparse
import io
import re
import subprocess
import xml.etree.ElementTree as ET

from PIL import Image, ImageColor

SVG_NS = "http://www.w3.org/2000/svg"


def coverage(root, path, width, height):
    svg = ET.Element(f"{{{SVG_NS}}}svg", {"viewBox": root.get("viewBox")})
    shape = ET.SubElement(svg, f"{{{SVG_NS}}}path", dict(path.attrib))
    shape.set("style", f"{path.get('style', '')};fill:#000000;fill-opacity:1")
    png = subprocess.run(
        ["rsvg-convert", "-w", str(width), "-h", str(height)],
        input=ET.tostring(svg),
        capture_output=True,
        check=True,
    ).stdout
    return [a / 255 for a in Image.open(io.BytesIO(png)).getchannel("A").tobytes()]


def main():
    ET.register_namespace("", SVG_NS)
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input")
    parser.add_argument("height", type=int, help="height in pixels the logo is drawn at")
    parser.add_argument("output")
    args = parser.parse_args()

    root = ET.parse(args.input).getroot()
    if any(element.tag == f"{{{SVG_NS}}}g" for element in root.iter()):
        raise ValueError("groups are not supported")
    view_box = [float(v) for v in root.get("viewBox").split()]
    width = round(view_box[2] * args.height / view_box[3])

    colors = []
    layers = []
    for path in root.iter(f"{{{SVG_NS}}}path"):
        match = re.search(r"fill:(#[0-9a-fA-F]{6})", path.get("style", ""))
        if not match:
            raise ValueError(f"path without a solid fill: {path.get('id')}")
        colors.append(ImageColor.getrgb(match.group(1)))
        layers.append(coverage(root, path, width, args.height))

    indices = bytearray(width * args.height)
    for pixel in range(len(indices)):
        best, best_visible = 0, None
        remaining = 1.0  # Part of the pixel not covered by the layers above
        for layer in range(len(layers) - 1, -1, -1):
            alpha = layers[layer][pixel]
            visible = alpha * remaining
            if best_visible is None or visible > best_visible:
                best, best_visible = layer + 1, visible
            remaining *= 1 - alpha
        indices[pixel] = best if best_visible > remaining else 0

    image = Image.frombytes("P", (width, args.height), bytes(indices))
    image.putpalette([0, 0, 0] + [c for color in colors for c in color])
    image.save(args.output, transparency=0)


if __name__ == "__main__":
    main()
