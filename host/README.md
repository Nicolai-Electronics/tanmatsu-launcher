# Launcher on the PC

This folder builds the launcher's GUI for the PC: the real screens from `main/menu`, `main/common` and
`components/gui`, drawn by the same pax-graphics code, on a simulated board. It is used for:

- **GUI tests** (`make gui-test`): scripted input, screenshots compared with reference images. Runs in CI.
- **The simulator** (`make sim`): the launcher in a window, to try a GUI change without flashing.

Both take `DEVICE=<target>` like the firmware build: `tanmatsu`, `mch2022`, `kami`, `hackaday2025` and
`esp32-p4-function-ev-board`. The device build must be configured first (`make build` or `make reconfigure`):
the host build reuses its `build/<device>/config/sdkconfig.h` and `managed_components/` (or the local clones
in `components/`, as the firmware build does). `make gui-test` and `make sim` configure it when needed.

Requirements: a C compiler, CMake, zlib (development files) and, for the simulator only, SDL2
(`sdl2-compat` on Arch, `libsdl2-dev` on Debian/Ubuntu).

## Commands

```sh
make gui-test DEVICE=mch2022         # run all tests for one device
make gui-test-update DEVICE=mch2022  # write new reference images where screenshots differ
make sim DEVICE=kami                 # interactive window
make sim SIM_ARGS=--fresh            # ... starting from a clean file system and NVS
```

A failing test writes its screenshots and a `<shot>.diff.png` (differences in red) to
`build/host-<device>/gui-test/<test>/`. After an intended GUI change, run `make gui-test-update` for each
device, **look at the changed images** in `host/golden/` (e.g. with `git diff`), and commit them with the change.

Simulator keys on devices with a keyboard: arrows, Return, Esc, Backspace, Tab, Home, End, Page Up/Down,
F1–F12, Super, and text. On devices with buttons (mch2022, kami): arrows (joystick), Return (A), Backspace (B),
Space (joystick press), Esc (Home), M (Menu), S (Start), Tab (Select). Pause is the power button, Scroll Lock
connects or disconnects the charger. Print Screen saves `sim-screenshot.png`. Insert connects or disconnects a USB keyboard (targets with USB host);
while one is connected, the PC keyboard types text.

## Tests

`src/unit_test.c` holds unit tests of launcher code that runs without the launcher (e.g. the pgui glue); ctest runs
it as the test `unit` on every device. The script tests:

Each `tests/<name>.txt` is a test; its screenshots are compared with `golden/<device>/<name>/<shot>.png`.

```
devices tanmatsu hackaday2025   # optional: only run on these devices
key right                       # press and release a key (BadgeLink names, see host_input.c)
key f5 fn                       # ... with modifiers
press return / release return   # hold, release
type Hello                      # type text (keyboard events)
power                           # press and release the power button
wait 1000                       # let 1000 ms pass
shot settings                   # screenshot, compared with settings.png
sdcard on                       # insert (or remove: off) the SD card
charger off                     # disconnect (or connect: on) the charger
charging on                     # the battery charges (or not: off) while the charger is connected
battery 100                     # set the remaining battery charge in percent (default 80)
usbkeyboard on                  # connect (or disconnect: off) a USB keyboard; targets with USB host only
plugins on                      # install three fake plugins (or none: off); targets with launcher plugins only
apps on                         # install the test apps of host/apps in /int/apps (or remove /int/apps: off)
network on                      # connect to Wi-Fi, with host/repository as app repository (or disconnect: off)
```

The same scripts also run on a real device with `tools/gui_snapshots.py` (`make gui-snapshots`, see the
Makefile). Two commands are only for that and are ignored here: `device-skip REASON` (don't run this script on a
device) and `device-mask X Y W H` (ignore a rectangle of the next screenshot, e.g. live measurements).

Time is virtual and starts at 2026-01-01 00:00 UTC: it only passes while the launcher waits (a `wait`
command, `vTaskDelay`, a queue timeout). A screenshot is taken once the launcher has handled all earlier input
and waits for more. Every run therefore produces exactly the same pixels; a reference image matches or it does
not, there is no tolerance.

## How it works

| Part | Where |
|---|---|
| Build: launcher sources, pax, settings, cJSON; compile flags and `CONFIG_PAX_*` from the device's sdkconfig | `CMakeLists.txt` |
| ESP-IDF and FreeRTOS headers (only what the launcher uses) | `include/` |
| FreeRTOS queues and tasks, virtual clock, NVS (in memory or a file), logging | `src/compat/` |
| File system: `/int` and `/sd` are redirected to host folders (`-Wl,--wrap` on `fopen`, `stat`, ...); `/int` starts as a copy of `fat/<device>` | `src/compat/host_vfs.c` |
| BSP with each target's display format, size, rotation and input type | `src/bsp/host_bsp.c` |
| Fakes: Wi-Fi (not connected; a scan finds three networks), LoRa, radio, coprocessor, AppFS (empty, refuses new apps), HTTP (no network, or the fixture repository of `repository/` after `network on`, see `fakes/fake_http.c`), plugins (none), eFuse identity | `src/fakes/` |
| Start-up: the GUI part of `app_main()` | `src/host_app.c` |
| Test runner, simulator | `src/gui_test.c`, `src/sim.c` |

Values that could differ between runs (firmware version, MAC address, battery, time) are fixed.
When a screen needs a function the host does not have yet, the link fails: add a fake in `src/fakes/`.
