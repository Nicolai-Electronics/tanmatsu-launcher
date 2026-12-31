#!/usr/bin/env python3
"""Convert a bitmap logo into a small embedded PNG drawn with pax_insert_png_buf.

The launcher already links libspng through pax-codecs, so an embedded PNG adds no decoder code and only
its own size counts. To keep it small the image is reduced to a few colors without dithering (grey
images to the levels with the least squared error, color images to Pillow's k-means palette), stored
at the lowest bit depth that fits and compressed with zopfli. 16 levels look the same as the original
on an RGB565 panel. In an image with transparency, pixels under 50% alpha stay transparent and take one
of the colors: they are not drawn, so the logo shows on any background.

Requires Pillow. zopfli (pip install zopfli) makes the output about 10% smaller than Pillow alone.

Usage: png_to_pax_logo.py INPUT.png NAME OUTPUT_DIR [--colors N] [--height ROWS]
"""

import argparse
import io
import shlex
import shutil
import subprocess
import sys

from PIL import Image, ImageChops

try:
    import zopfli.png
except ImportError:
    zopfli = None


def is_grey(image):
    if image.mode in ("1", "L", "LA", "I", "I;16"):
        return True
    r, g, b = image.convert("RGB").split()
    return ImageChops.difference(r, g).getbbox() is None and ImageChops.difference(g, b).getbbox() is None


def grey_levels(histogram, count):
    """Return the grey levels with the least squared error for the histogram (optimal 1D quantization)."""
    n = [0]
    s = [0]
    ss = [0]
    for value, frequency in enumerate(histogram):
        n.append(n[-1] + frequency)
        s.append(s[-1] + frequency * value)
        ss.append(ss[-1] + frequency * value * value)

    def cost(a, b):
        weight = n[b] - n[a]
        return 0 if weight == 0 else (ss[b] - ss[a]) - (s[b] - s[a]) ** 2 / weight

    used = [v for v, f in enumerate(histogram) if f]
    if len(used) <= count:
        return used
    infinity = float("inf")
    best = [[infinity] * 257 for _ in range(count + 1)]
    split = [[0] * 257 for _ in range(count + 1)]
    best[0][0] = 0
    for j in range(1, count + 1):
        for b in range(j, 257):
            for a in range(j - 1, b):
                c = best[j - 1][a] + cost(a, b)
                if c < best[j][b]:
                    best[j][b] = c
                    split[j][b] = a
    levels = []
    b = 256
    for j in range(count, 0, -1):
        a = split[j][b]
        levels.append(round((s[b] - s[a]) / (n[b] - n[a])) if n[b] > n[a] else a)
        b = a
    return levels[::-1]


def has_alpha(image):
    return image.mode in ("RGBA", "LA", "PA") or "transparency" in image.info


def quantize_transparent(image, colors):
    """Palette entry 0 is transparent, the opaque pixels share the other entries."""
    rgba = image.convert("RGBA")
    opaque = [a >= 128 for a in rgba.getchannel("A").tobytes()]
    rgb = rgba.convert("RGB").tobytes()
    sample = b"".join(rgb[i * 3 : i * 3 + 3] for i, keep in enumerate(opaque) if keep)
    quantized = Image.frombytes("RGB", (len(sample) // 3, 1), sample).quantize(
        colors - 1, kmeans=8, dither=Image.Dither.NONE
    )
    opaque_indices = iter(quantized.tobytes())
    used = max(quantized.tobytes()) + 1
    indexed = Image.frombytes("P", image.size, bytes(next(opaque_indices) + 1 if keep else 0 for keep in opaque))
    indexed.putpalette([0, 0, 0] + quantized.getpalette()[: 3 * used])
    indexed.info["transparency"] = 0
    return indexed, used + 1


def quantize(image, colors):
    if has_alpha(image):
        return quantize_transparent(image, colors)
    if is_grey(image):
        grey = image.convert("L")
        levels = grey_levels(grey.histogram(), colors)
        lut = [min(range(len(levels)), key=lambda i: abs(levels[i] - v)) for v in range(256)]
        indexed = Image.frombytes("P", grey.size, grey.point(lut).tobytes())
        indexed.putpalette([c for level in levels for c in (level, level, level)])
        return indexed, len(levels)
    indexed = image.convert("RGB").quantize(colors, kmeans=8, dither=Image.Dither.NONE)
    return indexed, len(indexed.getcolors())


def encode(indexed, colors):
    bits = next(b for b in (1, 2, 4, 8) if colors <= 1 << b)
    buffer = io.BytesIO()
    indexed.save(buffer, format="PNG", bits=bits, optimize=True)
    data = buffer.getvalue()
    if zopfli is None:
        print("zopfli is not installed (pip install zopfli), the PNG is not as small as it can be", file=sys.stderr)
        return data
    return zopfli.png.optimize(data, filter_strategies="01234mepb", num_iterations=30, num_iterations_large=15)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("input")
    parser.add_argument("name", help="C identifier and file name, e.g. hackaday2025_logo")
    parser.add_argument("output_dir")
    parser.add_argument("--colors", type=int, default=16, help="number of colors or grey levels (default 16)")
    parser.add_argument("--height", type=int, help="keep only the top HEIGHT rows, e.g. those above the status line")
    args = parser.parse_args()

    image = Image.open(args.input)
    if args.height:
        image = image.crop((0, 0, image.width, min(args.height, image.height)))
    indexed, colors = quantize(image, args.colors)
    png = encode(indexed, colors)
    print(f"{image.width}x{image.height}, {colors} colors, {len(png)} bytes", file=sys.stderr)

    name = args.name
    upper = name.upper()
    banner = f"// Generated by tools/png_to_pax_logo.py {shlex.join(sys.argv[1:])}, do not edit\n\n"
    with open(f"{args.output_dir}/{name}.h", "w") as header:
        header.write(
            f"{banner}"
            f"#pragma once\n\n"
            f"#include <stdbool.h>\n"
            f'#include "pax_types.h"\n\n'
            f"#define {upper}_WIDTH  {image.width}\n"
            f"#define {upper}_HEIGHT {image.height}\n\n"
            f"bool {name}_draw(pax_buf_t* buf, int x, int y);\n"
        )
    with open(f"{args.output_dir}/{name}.c", "w") as source:
        source.write(
            f"{banner}"
            f'#include "{name}.h"\n'
            f"#include <stdint.h>\n"
            f'#include "pax_codecs.h"\n\n'
            f"static const uint8_t png[] = {{\n"
        )
        for row in range(0, len(png), 16):
            source.write("    " + " ".join(f"0x{b:02X}," for b in png[row : row + 16]) + "\n")
        source.write(
            f"}};\n\n"
            f"bool {name}_draw(pax_buf_t* buf, int x, int y) {{\n"
            f"    pax_join();\n"
            f"    return pax_insert_png_buf(buf, png, sizeof(png), x, y, 0);\n"
            f"}}\n"
        )
    if shutil.which("clang-format"):
        subprocess.run(
            ["clang-format", "-i", f"{args.output_dir}/{name}.h", f"{args.output_dir}/{name}.c"], check=True
        )


if __name__ == "__main__":
    main()
