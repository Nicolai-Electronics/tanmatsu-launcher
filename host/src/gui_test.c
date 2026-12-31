// SPDX-License-Identifier: MIT
// Headless GUI test runner.
//
// Runs the launcher with a script of input and screenshot commands, and compares every screenshot with a reference
// image. Time is virtual: it only passes when the launcher waits, so every run renders exactly the same frames.
//
//   gui_test [options] SCRIPT
//     --reference DIR  Reference images (default: none, screenshots are only written)
//     --output DIR     Where to write screenshots, and a <name>.diff.png for every mismatch (default: .)
//     --root DIR       Folder for the simulated file systems (default: <output>/root)
//     --update         Write missing or different reference images instead of failing
//
// Script commands, one per line (# starts a comment):
//   devices NAME...         Only run on these devices (the script is skipped elsewhere: exit code 77)
//   key NAME [MODIFIER...]  Press and release a key (BadgeLink names: up, return, f1, gamepad_a, ...)
//   press NAME [MODIFIER...] / release NAME [MODIFIER...]
//   type TEXT               Type text (the rest of the line)
//   wait MS                 Let MS milliseconds pass
//   shot NAME               Take a screenshot and compare it with NAME.png in the reference folder
//   sdcard on|off           Insert or remove the SD card
//   usbkeyboard on|off      Connect or disconnect a USB keyboard (only on targets with USB host)
//   plugins on|off          Install three fake plugins, or none (only on targets with launcher plugins)
//   apps on|off             Install the test apps of host/apps in /int/apps, or remove /int/apps
//   network on|off          Connect to Wi-Fi with the fixture repository of host/repository as server, or disconnect
//   device-skip / device-mask  Only used on a real device (tools/gui_snapshots.py), ignored here
//
// A screenshot is taken when the launcher waits for input, after it has handled all earlier input.

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "host.h"
#include "host_input.h"
#include "host_png.h"

#define EXIT_SKIPPED 77

static const char* script_path    = NULL;
static const char* reference_dir  = NULL;
static const char* output_dir     = ".";
static bool        update         = false;
static FILE*       script         = NULL;
static int         line_number    = 0;
static uint64_t    wait_remaining = 0;  // Virtual time left of the current "wait" command
static int         shots          = 0;
static int         failures       = 0;

static void fail(const char* format, const char* argument) {
    fprintf(stderr, "%s:%d: ", script_path, line_number);
    fprintf(stderr, format, argument);
    fputc('\n', stderr);
    exit(2);
}

static void make_dirs(const char* path) {
    char buffer[PATH_MAX];
    snprintf(buffer, sizeof(buffer), "%s", path);
    for (char* p = buffer + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            mkdir(buffer, 0755);
            *p = '/';
        }
    }
    mkdir(buffer, 0755);
}

static void finish(void) {
    printf("%s: %d screenshot(s), %d failure(s)\n", script_path, shots, failures);
    fflush(stdout);
    exit(failures ? 1 : 0);
}

static void take_screenshot(const char* name) {
    const host_display_info_t* info   = host_display_get_info();
    size_t                     width  = info->ui_width;
    size_t                     height = info->ui_height;
    uint8_t*                   rgb    = malloc(width * height * 3);
    host_display_get_rgb(rgb);
    shots++;

    char path[PATH_MAX];
    snprintf(path, sizeof(path), "%s/%s.png", output_dir, name);
    if (!host_png_write(path, rgb, width, height)) {
        fail("cannot write %s", path);
    }

    if (reference_dir == NULL) {
        free(rgb);
        return;
    }

    char reference_path[PATH_MAX];
    snprintf(reference_path, sizeof(reference_path), "%s/%s.png", reference_dir, name);
    size_t   reference_width = 0, reference_height = 0;
    uint8_t* reference = host_png_read(reference_path, &reference_width, &reference_height);

    size_t different = 0;
    if (reference != NULL && reference_width == width && reference_height == height) {
        uint8_t* diff = calloc(width * height, 3);
        for (size_t i = 0; i < width * height; i++) {
            if (memcmp(rgb + 3 * i, reference + 3 * i, 3) != 0) {
                different++;
                diff[3 * i] = 0xff;  // Differences in red on a dimmed copy of the screenshot
            } else {
                diff[3 * i + 0] = rgb[3 * i + 0] / 4;
                diff[3 * i + 1] = rgb[3 * i + 1] / 4;
                diff[3 * i + 2] = rgb[3 * i + 2] / 4;
            }
        }
        if (different > 0 && !update) {
            char diff_path[PATH_MAX];
            snprintf(diff_path, sizeof(diff_path), "%s/%s.diff.png", output_dir, name);
            host_png_write(diff_path, diff, width, height);
        }
        free(diff);
    }

    if (reference == NULL || reference_width != width || reference_height != height || different > 0) {
        if (update) {
            make_dirs(reference_dir);
            host_png_write(reference_path, rgb, width, height);
            printf("%s: %s reference %s\n", script_path, reference ? "updated" : "created", reference_path);
        } else if (reference == NULL) {
            fprintf(stderr, "%s:%d: no reference image %s\n", script_path, line_number, reference_path);
            failures++;
        } else if (reference_width != width || reference_height != height) {
            fprintf(stderr, "%s:%d: %s: size is %zux%zu, reference is %zux%zu\n", script_path, line_number, name,
                    width, height, reference_width, reference_height);
            failures++;
        } else {
            fprintf(stderr, "%s:%d: %s: %zu pixel(s) differ from the reference (see %s/%s.diff.png)\n", script_path,
                    line_number, name, different, output_dir, name);
            failures++;
        }
    }
    free(reference);
    free(rgb);
}

// Read the arguments of a key command: a key name and optional modifiers.
static const host_key_t* parse_key(char* arguments, uint32_t* out_modifiers) {
    char* name = strtok(arguments, " \t");
    if (name == NULL) fail("%s: missing key name", "key");
    const host_key_t* key = host_key_by_name(name);
    if (key == NULL) fail("unknown key '%s'", name);
    *out_modifiers = 0;
    for (char* modifier = strtok(NULL, " \t"); modifier != NULL; modifier = strtok(NULL, " \t")) {
        uint32_t value = host_modifier_by_name(modifier);
        if (value == 0) fail("unknown modifier '%s'", modifier);
        *out_modifiers |= value;
    }
    return key;
}

// Runs script commands until one of them produces input or lets time pass.
// Returns the virtual time to let pass (0 when input was produced).
static uint64_t run_script(void) {
    char line[1024];
    while (fgets(line, sizeof(line), script) != NULL) {
        line_number++;
        line[strcspn(line, "\r\n")] = '\0';
        char* hash = strchr(line, '#');
        if (hash != NULL) *hash = '\0';
        char* command = line + strspn(line, " \t");
        if (*command == '\0') continue;
        char* arguments = command + strcspn(command, " \t");
        if (*arguments != '\0') {
            *arguments++ = '\0';
            arguments += strspn(arguments, " \t");
        }
        // Trim trailing white space (but keep it inside "type" text)
        for (char* end = arguments + strlen(arguments); end > arguments && (end[-1] == ' ' || end[-1] == '\t');) {
            *--end = '\0';
        }

        if (strcmp(command, "devices") == 0) {
            // Handled before the launcher starts
        } else if (strncmp(command, "device-", 7) == 0) {
            // Only for tools/gui_snapshots.py, which runs the scripts on a real device
        } else if (strcmp(command, "key") == 0 || strcmp(command, "press") == 0 || strcmp(command, "release") == 0) {
            uint32_t          modifiers = 0;
            const host_key_t* key       = parse_key(arguments, &modifiers);
            if (strcmp(command, "release") != 0) host_input_key(key, true, modifiers);
            if (strcmp(command, "press") != 0) host_input_key(key, false, modifiers);
            return 0;
        } else if (strcmp(command, "power") == 0) {
            if (*arguments != '\0') fail("power: unexpected '%s'", arguments);
            host_input_power_button(true);
            host_input_power_button(false);
            return 0;
        } else if (strcmp(command, "type") == 0) {
            for (char* c = arguments; *c; c++) {
                host_input_char(*c, 0);
            }
            return 0;
        } else if (strcmp(command, "wait") == 0) {
            char* end = NULL;
            long  ms  = strtol(arguments, &end, 10);
            if (end == arguments || *end != '\0' || ms < 0) fail("wait: invalid time '%s'", arguments);
            if (ms > 0) return (uint64_t)ms * 1000;
        } else if (strcmp(command, "shot") == 0) {
            if (*arguments == '\0' || strchr(arguments, '/') != NULL) fail("shot: invalid name '%s'", arguments);
            take_screenshot(arguments);
        } else if (strcmp(command, "sdcard") == 0) {
            if (strcmp(arguments, "on") != 0 && strcmp(arguments, "off") != 0) fail("sdcard: '%s'", arguments);
            host_bsp_set_sd_card_present(strcmp(arguments, "on") == 0);
        } else if (strcmp(command, "charger") == 0) {
            if (strcmp(arguments, "on") != 0 && strcmp(arguments, "off") != 0) fail("charger: '%s'", arguments);
            host_bsp_set_power_supply_present(strcmp(arguments, "on") == 0);
        } else if (strcmp(command, "charging") == 0) {
            if (strcmp(arguments, "on") != 0 && strcmp(arguments, "off") != 0) fail("charging: '%s'", arguments);
            host_bsp_set_charging(strcmp(arguments, "on") == 0);
        } else if (strcmp(command, "battery") == 0) {
            char* end        = NULL;
            long  percentage = strtol(arguments, &end, 10);
            if (end == arguments || *end != '\0' || percentage < 0 || percentage > 100) {
                fail("battery: invalid percentage '%s'", arguments);
            }
            host_bsp_set_battery_percentage(percentage);
        } else if (strcmp(command, "usbkeyboard") == 0) {
            if (strcmp(arguments, "on") != 0 && strcmp(arguments, "off") != 0) fail("usbkeyboard: '%s'", arguments);
            if (!host_usb_keyboard_supported()) fail("usbkeyboard: %s has no USB host (use a devices line)", HOST_DEVICE);
            host_usb_keyboard_set_connected(strcmp(arguments, "on") == 0);
        } else if (strcmp(command, "plugins") == 0) {
            if (strcmp(arguments, "on") != 0 && strcmp(arguments, "off") != 0) fail("plugins: '%s'", arguments);
            if (!host_plugins_supported()) fail("plugins: %s has no launcher plugins (use a devices line)", HOST_DEVICE);
            host_plugins_set_installed(strcmp(arguments, "on") == 0);
        } else if (strcmp(command, "apps") == 0) {
            if (strcmp(arguments, "on") != 0 && strcmp(arguments, "off") != 0) fail("apps: '%s'", arguments);
            host_vfs_set_test_apps(strcmp(arguments, "on") == 0);
        } else if (strcmp(command, "network") == 0) {
            if (strcmp(arguments, "on") != 0 && strcmp(arguments, "off") != 0) fail("network: '%s'", arguments);
            host_network_set_connected(strcmp(arguments, "on") == 0);
        } else {
            fail("unknown command '%s'", command);
        }
    }
    finish();
    return 0;
}

void host_frontend_wait_input(uint64_t timeout_us) {
    if (wait_remaining == 0) {
        wait_remaining = run_script();
        if (wait_remaining == 0) {
            return;  // Input was produced
        }
    }
    // Let time pass: until the launcher's timeout, or until the "wait" command is done.
    uint64_t step = wait_remaining < timeout_us ? wait_remaining : timeout_us;
    host_time_advance_us(step);
    wait_remaining -= step;
}

void host_frontend_display_updated(void) {
}

// The "devices" line, if the script has one, says where it runs.
static bool script_runs_on_device(void) {
    char line[1024];
    bool runs = true;
    while (fgets(line, sizeof(line), script) != NULL) {
        char* command = line + strspn(line, " \t");
        if (strncmp(command, "devices", 7) == 0 && (command[7] == ' ' || command[7] == '\t')) {
            runs = false;
            for (char* name = strtok(command + 7, " \t\r\n"); name != NULL; name = strtok(NULL, " \t\r\n")) {
                if (strcmp(name, "#") == 0 || name[0] == '#') break;
                if (strcmp(name, HOST_DEVICE) == 0) runs = true;
            }
            break;
        }
    }
    rewind(script);
    return runs;
}

int main(int argc, char** argv) {
    const char* root_dir = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--reference") == 0 && i + 1 < argc) {
            reference_dir = argv[++i];
        } else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc) {
            output_dir = argv[++i];
        } else if (strcmp(argv[i], "--root") == 0 && i + 1 < argc) {
            root_dir = argv[++i];
        } else if (strcmp(argv[i], "--update") == 0) {
            update = true;
        } else if (argv[i][0] != '-' && script_path == NULL) {
            script_path = argv[i];
        } else {
            fprintf(stderr, "usage: %s [--reference DIR] [--output DIR] [--root DIR] [--update] SCRIPT\n", argv[0]);
            return 2;
        }
    }
    if (script_path == NULL) {
        fprintf(stderr, "usage: %s [--reference DIR] [--output DIR] [--root DIR] [--update] SCRIPT\n", argv[0]);
        return 2;
    }

    script = fopen(script_path, "r");
    if (script == NULL) {
        fprintf(stderr, "%s: %s\n", script_path, strerror(errno));
        return 2;
    }
    if (!script_runs_on_device()) {
        printf("%s: skipped on %s\n", script_path, HOST_DEVICE);
        return EXIT_SKIPPED;
    }

    make_dirs(output_dir);
    char default_root[PATH_MAX];
    if (root_dir == NULL) {
        snprintf(default_root, sizeof(default_root), "%s/root", output_dir);
        root_dir = default_root;
    }

    // 2026-01-01 00:00:00 UTC
    host_time_init(false, 1767225600);
    host_nvs_init(NULL);
    host_vfs_init(root_dir, true);
    host_app_run();
    return 0;
}
