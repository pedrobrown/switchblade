// Pure helpers behind the Omarchy look on Linux, kept apart so tests can compile them alone.
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The panel's own corner radius: this, or more, leaves every corner as the views drew it.
#define SB_STYLE_RADIUS_STOCK 22.0f

// Hyprland's answer to j/getoption decoration:rounding, in logical pixels; -1 when it is not one.
static inline int sb_omarchy_parse_rounding(const char *json) {
    const char *p = json ? strstr(json, "\"int\"") : NULL;
    if (!p) return -1;
    p += 5;
    while (*p == ' ' || *p == ':') p++;
    if (*p < '0' || *p > '9') return -1;
    long v = strtol(p, NULL, 10);
    return v > 1000 ? 1000 : (int)v;
}

// The corner limit in points. `want` is the setting, negative to follow the compositor, whose
// `rounding` counts logical pixels and so shrinks as the interface scale grows.
static inline float sb_style_corner_limit(float want, int rounding, float ui_scale) {
    if (!isfinite(want)) return SB_STYLE_RADIUS_STOCK;
    if (want < 0.0f) {
        if (rounding < 0) return SB_STYLE_RADIUS_STOCK;
        want = (float)rounding / (ui_scale > 0.0f ? ui_scale : 1.0f);
    }
    return fminf(want, SB_STYLE_RADIUS_STOCK);
}

static inline bool sb_style_radii_clamp(bool weather_or_fade, float limit) {
    return !weather_or_fade && limit < SB_STYLE_RADIUS_STOCK;
}
