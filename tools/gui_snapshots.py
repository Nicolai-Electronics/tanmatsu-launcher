#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""
Screenshots of the launcher GUI on a real device, over BadgeLink.

Replays the GUI test scripts from host/tests/ (see host/README.md) on a connected device and saves a PNG for every
"shot" command. Run it on the current firmware to get a reference set, and again after a change, then compare:

    gui_snapshots.py capture --out DIR [--port /dev/ttyACM0] [--device tanmatsu] [SCRIPT...]
    gui_snapshots.py compare REFERENCE_DIR NEW_DIR [--mask-top 48]

capture: before every script the device is reset, so the script starts on the home screen, and its NVS settings are
saved; after the script they are restored and the device is reset once more at the end. Scripts with a "devices"
line that doesn't name --device, or with a "device-skip" line, are skipped.

compare: compares every PNG in REFERENCE_DIR with the one at the same path in NEW_DIR, ignoring the top --mask-top
rows (the header: clock, battery, Wi-Fi) and the rectangles of "device-mask" commands. Writes <shot>.diff.png next to
every screenshot that differs. Exit code 1 if any differs. Zero differing pixels is the pass mark.

Script commands used only here (the host test runner ignores them):
    device-skip REASON     Don't run this script on a device (e.g. it depends on Wi-Fi networks nearby)
    device-mask X Y W H    Ignore this rectangle in the next screenshot when comparing (e.g. live measurements)

Uses the Python environment of the BadgeLink tools: `make gui-snapshots` runs it in that environment.
"""

import argparse
import json
import os
import struct
import sys
import time
import zlib

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BADGELINK_TOOLS = [
    os.path.join(REPO, "components", "badgeteam__badgelink", "tools"),
    os.path.join(REPO, "managed_components", "badgeteam__badgelink", "tools"),
]

SETTLE_TIME = 0.5  # Seconds to let the launcher redraw before a screenshot
BOOT_TIMEOUT = 60  # Seconds to wait for the launcher after a reset
BOOT_SETTLE = 2.0  # Seconds to let the home screen appear after BadgeLink responds
MASKS_FILE = "masks.json"


# ---- PNG (8-bit RGB / RGBA, no interlacing: what the launcher and the host runner write) -----------------------------


def png_read(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG file")
    pos, idat = 8, b""
    width = height = color_type = None
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos : pos + 4])
        kind, body = data[pos + 4 : pos + 8], data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, color_type, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or color_type not in (2, 6) or interlace:
                raise ValueError(f"{path}: only 8-bit RGB(A) PNG files are supported")
        elif kind == b"IDAT":
            idat += body
    bpp = 3 if color_type == 2 else 4
    raw = zlib.decompress(idat)
    stride = width * bpp
    rgb = bytearray(width * height * 3)
    prev = bytearray(stride)
    pos = 0
    for y in range(height):
        filter_type = raw[pos]
        line = bytearray(raw[pos + 1 : pos + 1 + stride])
        pos += 1 + stride
        if filter_type == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 0xFF
        elif filter_type == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 0xFF
        elif filter_type == 3:
            for x in range(stride):
                left = line[x - bpp] if x >= bpp else 0
                line[x] = (line[x] + ((left + prev[x]) >> 1)) & 0xFF
        elif filter_type == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 0xFF
        prev = line  # The next row's filters need this row unfiltered, alpha included
        if bpp == 3:
            rgb[y * width * 3 : (y + 1) * width * 3] = line
        else:
            rgb[y * width * 3 : (y + 1) * width * 3] = bytes(b for i, b in enumerate(line) if i % 4 != 3)
    return width, height, rgb


def png_write(path, width, height, rgb):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

    rows = b"".join(b"\x00" + bytes(rgb[y * width * 3 : (y + 1) * width * 3]) for y in range(height))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(rows, 6)))
        f.write(chunk(b"IEND", b""))


# ---- Scripts -------------------------------------------------------------------------------------------------------


def parse_script(path):
    """Returns a list of (line_number, command, arguments)."""
    commands = []
    for number, line in enumerate(open(path), 1):
        line = line.split("#", 1)[0].rstrip()
        stripped = line.strip()
        if not stripped:
            continue
        command, _, arguments = stripped.partition(" ")
        commands.append((number, command, arguments.strip() if command != "type" else arguments.lstrip(" \t")))
    return commands


def script_skip_reason(commands, device):
    for _, command, arguments in commands:
        if command == "devices" and device not in arguments.split():
            return f"not for {device}"
        if command == "device-skip":
            return arguments or "device-skip"
        if command == "sdcard":
            return "inserts or removes the SD card, which can't be done remotely"
        if command == "usbkeyboard":
            return "connects or disconnects a USB keyboard, which can't be done remotely"
        if command == "plugins":
            return "installs fake plugins, which only exist in the PC build"
        if command == "apps":
            return "installs the PC build's test apps"
        if command == "network":
            return "uses the PC build's fixture repository as server"
        if command == "power":
            return "presses the power button, which can't be done remotely"
        if command in ("charger", "charging", "battery"):
            return "connects or disconnects the charger, which can't be done remotely"
    return None


# ---- Device --------------------------------------------------------------------------------------------------------


class Device:
    def __init__(self, port):
        for tools in BADGELINK_TOOLS:
            if os.path.exists(os.path.join(tools, "badgelink.py")):
                sys.path.insert(0, tools)
                break
        else:
            sys.exit("BadgeLink tools not found: build the launcher first (make build), then run make badgelink")
        import badgelink  # noqa: E402 (path set above)
        from serial import Serial

        self.badgelink = badgelink
        self.Serial = Serial
        self.port_name = port
        self.port = None
        self.link = None

    def connect(self, timeout=BOOT_TIMEOUT):
        start = time.time()
        while True:
            try:
                self.port = self.Serial(port=self.port_name, baudrate=115200)
                self.link = self.badgelink.Badgelink(self.port)
                self.link.device_info()
                return
            except Exception as error:  # The port disappears for a moment during a reset
                self.close()
                if time.time() - start > timeout:
                    sys.exit(f"The device on {self.port_name} does not respond: {error}")
                time.sleep(0.5)

    def close(self):
        if self.port is not None:
            try:
                self.port.close()
            except Exception:
                pass
        self.port = None
        self.link = None

    def reset(self):
        """Restart the device (like esptool does over the USB serial port) and wait for the launcher."""
        self.close()
        port = self.Serial(port=self.port_name, baudrate=115200)
        port.dtr = False
        port.rts = True
        time.sleep(0.1)
        port.rts = False
        port.close()
        time.sleep(1)
        self.connect()
        time.sleep(BOOT_SETTLE)

    def nvs_snapshot(self):
        values = {}
        for entry in self.link.nvs_list():
            values[(entry.namespc, entry.key)] = self.link.nvs_read(entry.namespc, entry.key, entry.type)
        return values

    def nvs_restore(self, snapshot):
        changed = 0
        current = self.nvs_snapshot()
        for (namespace, key), value in snapshot.items():
            if current.get((namespace, key)) != value:
                self.link.nvs_write(namespace, key, value)
                changed += 1
        for namespace, key in current.keys() - snapshot.keys():
            self.link.nvs_delete(namespace, key)
            changed += 1
        return changed

    def key(self, name, modifiers, press=True, release=True):
        if name not in self.badgelink.nav_keys:
            raise ValueError(f"unknown key '{name}'")
        mask = 0
        for modifier in modifiers:
            if modifier not in self.badgelink.input_modifiers:
                raise ValueError(f"unknown modifier '{modifier}'")
            mask |= self.badgelink.input_modifiers[modifier]
        self.link.input_key(self.badgelink.nav_keys[name], mask, press, release)

    def screenshot(self, path):
        devnull = open(os.devnull, "w")
        stdout, sys.stdout = sys.stdout, devnull  # BadgeLink prints download progress
        try:
            self.link.screenshot(path)
        finally:
            sys.stdout = stdout
            devnull.close()


def capture(args):
    scripts = args.scripts or sorted(
        os.path.join(REPO, "host", "tests", name)
        for name in os.listdir(os.path.join(REPO, "host", "tests"))
        if name.endswith(".txt")
    )
    device = Device(args.port)
    device.connect()
    failed = False
    try:
        for path in scripts:
            name = os.path.splitext(os.path.basename(path))[0]
            commands = parse_script(path)
            reason = script_skip_reason(commands, args.device)
            if reason:
                print(f"{name}: skipped ({reason})")
                continue

            out_dir = os.path.join(args.out, name)
            os.makedirs(out_dir, exist_ok=True)
            device.reset()
            nvs = device.nvs_snapshot()
            masks, pending_masks, shots = {}, [], 0
            try:
                for number, command, arguments in commands:
                    words = arguments.split()
                    if command in ("devices", "device-skip"):
                        pass
                    elif command in ("key", "press", "release"):
                        device.key(words[0], words[1:], command != "release", command != "press")
                    elif command == "type":
                        device.link.input_type(arguments)
                    elif command == "wait":
                        time.sleep(int(arguments) / 1000)
                    elif command == "device-mask":
                        pending_masks.append([int(word) for word in words])
                    elif command == "shot":
                        time.sleep(SETTLE_TIME)
                        device.screenshot(os.path.join(out_dir, arguments + ".png"))
                        if pending_masks:
                            masks[arguments] = pending_masks
                            pending_masks = []
                        shots += 1
                    else:
                        raise ValueError(f"unknown command '{command}'")
            except Exception as error:
                print(f"{path}:{number}: {error}")
                failed = True
            finally:
                restored = device.nvs_restore(nvs)
            with open(os.path.join(out_dir, MASKS_FILE), "w") as f:
                json.dump(masks, f, indent=1)
            print(f"{name}: {shots} screenshot(s)" + (f", {restored} NVS setting(s) restored" if restored else ""))
    finally:
        device.reset()  # Back to the home screen, with the restored settings loaded
        device.close()
    return 1 if failed else 0


def compare(args):
    different_shots = 0
    compared = 0
    for root, _, files in os.walk(args.reference):
        masks = {}
        if MASKS_FILE in files:
            masks = json.load(open(os.path.join(root, MASKS_FILE)))
        for file in sorted(files):
            if not file.endswith(".png") or file.endswith(".diff.png"):
                continue
            relative = os.path.relpath(os.path.join(root, file), args.reference)
            new_path = os.path.join(args.new, relative)
            if not os.path.exists(new_path):
                print(f"{relative}: missing in {args.new}")
                different_shots += 1
                continue
            width, height, reference = png_read(os.path.join(root, file))
            new_width, new_height, new = png_read(new_path)
            compared += 1
            if (width, height) != (new_width, new_height):
                print(f"{relative}: size {new_width}x{new_height}, reference is {width}x{height}")
                different_shots += 1
                continue
            ignore = bytearray(width * height)
            for y in range(min(args.mask_top, height)):
                ignore[y * width : (y + 1) * width] = b"\x01" * width
            for x0, y0, w, h in masks.get(file[:-4], []):
                for y in range(max(0, y0), min(height, y0 + h)):
                    for x in range(max(0, x0), min(width, x0 + w)):
                        ignore[y * width + x] = 1
            differing = 0
            diff = bytearray(len(new))
            for i in range(width * height):
                p = 3 * i
                if not ignore[i] and new[p : p + 3] != reference[p : p + 3]:
                    differing += 1
                    diff[p] = 0xFF
                else:
                    diff[p], diff[p + 1], diff[p + 2] = new[p] >> 2, new[p + 1] >> 2, new[p + 2] >> 2
            if differing:
                png_write(new_path[:-4] + ".diff.png", width, height, diff)
                print(f"{relative}: {differing} pixel(s) differ")
                different_shots += 1
    print(f"{compared} screenshot(s) compared, {different_shots} differ")
    return 1 if different_shots else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("capture", help="replay the scripts on a device and save screenshots")
    p.add_argument("--out", required=True, help="folder for the screenshots")
    p.add_argument("--port", default="/dev/ttyACM0", help="serial port of the device (default /dev/ttyACM0)")
    p.add_argument("--device", default="tanmatsu", help="device name for the scripts' devices lines")
    p.add_argument("scripts", nargs="*", help="scripts to run (default: all of host/tests/)")
    p = sub.add_parser("compare", help="compare two sets of screenshots")
    p.add_argument("reference")
    p.add_argument("new")
    p.add_argument("--mask-top", type=int, default=48, help="rows at the top to ignore (default 48: the header)")
    args = parser.parse_args()
    sys.exit(capture(args) if args.command == "capture" else compare(args))


if __name__ == "__main__":
    main()
