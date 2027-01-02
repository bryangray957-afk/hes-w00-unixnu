// SPDX-License-Identifier: BSD-2-Clause-Patent
// User-session display rotation helper for HES-W00 (UID 501).
// Uses SkyLight SLSSetDisplayRotation on the built-in panel only.
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { double x, y, w, h; } HesDesktopBounds;
typedef struct {
    uint32_t (*main_display)(void);
    int (*active)(uint32_t, uint32_t *, uint32_t *);
    HesDesktopBounds (*bounds)(uint32_t);
    double (*rotation)(uint32_t);
    int (*set)(uint32_t, int);
    int (*pause)(useconds_t);
    uint32_t (*builtin)(uint32_t);
    uint32_t (*vendor)(uint32_t);
    uint32_t (*model)(uint32_t);
} HesDesktop;

static uint32_t hes_panel_id(const HesDesktop *api) {
    uint32_t list[3] = {0}, n = 0, internal = 0, panel = 0;
    if (api->active(3, list, &n) || !n || n > 2) return 0;
    const uint32_t main_id = api->main_display();
    for (unsigned i = 0; i < n; i++) {
        uint32_t id = list[i];
        if (!id) return 0;
        if (api->builtin && api->builtin(id)) {
            if (internal) return 0;
            internal = id;
        }
        uint32_t vendor = api->vendor ? api->vendor(id) : 0;
        if (vendor == 0x55d8 && api->model && api->model(id) <= 1) {
            if (panel) return 0;
            panel = id;
        }
        if (n == 1 && id == main_id && !vendor && !internal) return id;
    }
    if (internal && panel && internal != panel) return 0;
    return internal ? internal : panel;
}

static int hes_desktop_read(const HesDesktop *api, uint32_t id, int *angle, unsigned *w, unsigned *h) {
    if (!id || hes_panel_id(api) != id) return 0;
    HesDesktopBounds rect = api->bounds(id);
    double deg = api->rotation(id);
    if (!(rect.w >= 360 && rect.w <= 2304 && rect.h >= 360 && rect.h <= 2304)) return 0;
    if (deg != 0 && deg != 90 && deg != 180 && deg != 270 && deg != -90) return 0;
    *w = (unsigned)rect.w;
    *h = (unsigned)rect.h;
    *angle = (deg == -90) ? 270 : (int)deg;
    return 1;
}

static int hes_wait_panel(const HesDesktop *api, unsigned tries, uint32_t *out_id,
                          int *out_angle, unsigned *out_w, unsigned *out_h) {
    for (unsigned i = 0; i < tries; i++) {
        uint32_t id = hes_panel_id(api);
        if (hes_desktop_read(api, id, out_angle, out_w, out_h)) {
            *out_id = id;
            return 1;
        }
        if (i + 1 < tries) api->pause(250000);
    }
    return 0;
}

static int hes_apply_rotation(const HesDesktop *api, uint32_t id, int target) {
    int angle = 0;
    unsigned w = 0, h = 0;
    if (!hes_desktop_read(api, id, &angle, &w, &h)) {
        fprintf(stderr, "hes-rotate: panel unreadable before set\n");
        return 1;
    }
    if (angle == target) {
        printf("rotation=%d size=%ux%u (unchanged)\n", angle, w, h);
        return 0;
    }
    const int rc = api->set(id, target);
    const int want_landscape = (target == 90 || target == 270);
    unsigned stable = 0;
    for (unsigned i = 0; i < 16; i++) {
        api->pause(250000);
        if (!hes_desktop_read(api, id, &angle, &w, &h)) {
            stable = 0;
            continue;
        }
        const int is_landscape = (w > h);
        if (angle == target && is_landscape == want_landscape) {
            if (++stable == 2) {
                printf("rotation=%d size=%ux%u rc=%d\n", angle, w, h, rc);
                return 0;
            }
        } else {
            stable = 0;
        }
    }
    fprintf(stderr, "hes-rotate: timeout target=%d current=%d size=%ux%u rc=%d\n", target, angle, w, h, rc);
    return rc ? rc : 1;
}

int main(int argc, const char **argv) {
    if (getuid() != 501 || geteuid() != 501) {
        fprintf(stderr, "hes-rotate: must run as UID 501\n");
        return 1;
    }
    const char *mode = (argc >= 2) ? argv[1] : "--toggle";
    int explicit_angle = -1;
    if (strcmp(mode, "--toggle") == 0 || strcmp(mode, "--landscape") == 0 ||
        strcmp(mode, "--portrait") == 0 || strcmp(mode, "--login") == 0 ||
        strcmp(mode, "--status") == 0) {
        /* recognized mode */
    } else if (strcmp(mode, "--angle") == 0 && argc == 3) {
        char *end = NULL;
        long val = strtol(argv[2], &end, 10);
        if (!end || *end != '\0' || (val != 0 && val != 90 && val != 180 && val != 270)) {
            fprintf(stderr, "hes-rotate: invalid angle (use 0, 90, 180, or 270)\n");
            return 2;
        }
        explicit_angle = (int)val;
    } else {
        fprintf(stderr, "usage: hes-rotate [--toggle|--landscape|--portrait|--login|--status|--angle <0|90|180|270>]\n");
        return 2;
    }

    void *cg = dlopen("/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics", RTLD_NOW | RTLD_LOCAL);
    void *sl = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_NOW | RTLD_LOCAL);
    if (!cg || !sl) {
        fprintf(stderr, "hes-rotate: failed to load CoreGraphics/SkyLight\n");
        return 1;
    }
    HesDesktop api = {
        dlsym(cg, "CGMainDisplayID"),
        dlsym(cg, "CGGetActiveDisplayList"),
        dlsym(cg, "CGDisplayBounds"),
        dlsym(cg, "CGDisplayRotation"),
        dlsym(sl, "SLSSetDisplayRotation"),
        usleep,
        dlsym(cg, "CGDisplayIsBuiltin"),
        dlsym(cg, "CGDisplayVendorNumber"),
        dlsym(cg, "CGDisplayModelNumber"),
    };
    if (!api.main_display || !api.active || !api.bounds || !api.rotation || !api.set) {
        fprintf(stderr, "hes-rotate: missing required display APIs\n");
        return 1;
    }

    const unsigned tries = (strcmp(mode, "--login") == 0) ? 60u : 12u;
    uint32_t id = 0;
    int angle = 0;
    unsigned w = 0, h = 0;
    if (!hes_wait_panel(&api, tries, &id, &angle, &w, &h)) {
        fprintf(stderr, "hes-rotate: built-in panel not found\n");
        return 1;
    }

    if (strcmp(mode, "--status") == 0) {
        printf("rotation=%d size=%ux%u\n", angle, w, h);
        return 0;
    }
    if (strcmp(mode, "--login") == 0) {
        if (angle == 0 && w < h && w * 8 == h * 5) {
            return hes_apply_rotation(&api, id, 270);
        }
        printf("rotation=%d size=%ux%u (login unchanged)\n", angle, w, h);
        return 0;
    }
    if (strcmp(mode, "--landscape") == 0) return hes_apply_rotation(&api, id, 270);
    if (strcmp(mode, "--portrait") == 0) return hes_apply_rotation(&api, id, 0);
    if (explicit_angle >= 0) return hes_apply_rotation(&api, id, explicit_angle);

    const int target = (angle == 0 || angle == 180) ? 270 : 0;
    return hes_apply_rotation(&api, id, target);
}
