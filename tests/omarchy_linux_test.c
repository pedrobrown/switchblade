// The Omarchy look on Linux: Hyprland's rounding answer, the corner limit, which records the clamp
// skips, and the interface font family (needs fontconfig with at least one monospace font).
//   clang -std=c11 -O2 -Wall -Wextra -Werror -Ilibs/gui2/linux -Ilibs/ui/mac -Ilibs/switchblade_host/mac \
//     tests/omarchy_linux_test.c libs/gui2/linux/text_linux.c libs/gui2/linux/text_linux_fallback.c \
//     libs/gui2/linux/text_linux_family.c $(pkg-config --cflags --libs freetype2 harfbuzz fontconfig cairo) \
//     -lpthread -lm -o .build/omarchy_linux_test && .build/omarchy_linux_test
#define _GNU_SOURCE
#include "omarchy_linux.h"
#include "text_linux_atlas.h"
#include "text_linux_family.h"
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL: %s:%d %s\n", __FILE__, __LINE__, #cond); exit(1); } } while (0)

static bool set_family(const char *s) { return sb_text_family_set((const uint8_t *)s, strlen(s)); }

static uint64_t width(Gui2LinuxText *t, const char *s) {
    return gui2_linux_text_measure_milli(t, (const uint8_t *)s, (uint32_t)strlen(s), 16u * 16u, 0, 2.0f);
}

static void write_conf(const char *dir, const char *family) {
    char path[600];
    snprintf(path, sizeof(path), "%s/fontconfig/fonts.conf", dir);
    FILE *f = fopen(path, "w");
    CHECK(f);
    fprintf(f, "<?xml version=\"1.0\"?><!DOCTYPE fontconfig SYSTEM \"fonts.dtd\"><fontconfig>"
               "<match target=\"pattern\"><test name=\"family\" qual=\"any\"><string>monospace</string></test>"
               "<edit name=\"family\" mode=\"prepend_first\" binding=\"strong\"><string>%s</string></edit></match></fontconfig>\n", family);
    CHECK(fclose(f) == 0);
}

int main(void) {
    CHECK(sb_omarchy_parse_rounding("{\"option\": \"decoration:rounding\", \"int\": 0, \"set\": true }") == 0);
    CHECK(sb_omarchy_parse_rounding("{\"int\":12}") == 12);
    CHECK(sb_omarchy_parse_rounding("{\"int\": -4}") == -1);
    CHECK(sb_omarchy_parse_rounding("no such option") == -1 && sb_omarchy_parse_rounding(NULL) == -1);

    CHECK(sb_style_corner_limit(22.0f, 0, 1.0f) == 22.0f && sb_style_corner_limit(30.0f, 0, 1.0f) == 22.0f);
    CHECK(sb_style_corner_limit(0.0f, 12, 1.0f) == 0.0f && sb_style_corner_limit(6.0f, 12, 1.3f) == 6.0f);
    CHECK(sb_style_corner_limit(-1.0f, -1, 1.0f) == 22.0f); // not Hyprland: the stock corners
    CHECK(sb_style_corner_limit(-1.0f, 0, 1.0f) == 0.0f);
    CHECK(fabsf(sb_style_corner_limit(-1.0f, 13, 1.3f) - 10.0f) < 0.001f);
    CHECK(sb_style_corner_limit(NAN, 0, 1.0f) == 22.0f);
    CHECK(sb_style_radii_clamp(false, 0.0f) && !sb_style_radii_clamp(false, 22.0f) && !sb_style_radii_clamp(true, 0.0f));

    char dir[] = "/tmp/sb-omarchy-font-XXXXXX";
    CHECK(mkdtemp(dir));
    char sub[600];
    snprintf(sub, sizeof(sub), "%s/fontconfig", dir);
    CHECK(mkdir(sub, 0700) == 0);
    setenv("XDG_CONFIG_HOME", dir, 1);

    Gui2LinuxText *t = gui2_linux_text_create();
    CHECK(t);
    SbTextFaces stock, f;
    (void)sb_text_faces_load(&stock);
    uint64_t wi = width(t, "iiii"), wm = width(t, "MMMM");
    CHECK(wi < wm);

    CHECK(!sb_text_family_refresh()); // nothing to watch while the stock font draws
    CHECK(set_family("monospace") && !set_family("monospace"));
    CHECK(width(t, "iiii") == width(t, "MMMM"));
    (void)sb_text_faces_load(&f);
    CHECK(strcmp(f.mono_reg.path, f.sans_reg.path) == 0 && strcmp(f.serif_reg.path, f.sans_reg.path) == 0);
    char drawn[SB_TEXT_FAMILY_MAX + 1u];
    sb_text_family_drawn(drawn, sizeof(drawn));
    CHECK(strcmp(drawn, "Inter") != 0 && strcmp(drawn, "monospace") != 0);
    CHECK(!sb_text_family_refresh());

    // The first `omarchy font set` creates a fonts.conf fontconfig was not watching.
    uint32_t gen = sb_text_family_gen();
    write_conf(dir, "DejaVu Sans");
    CHECK(sb_text_family_refresh() && sb_text_family_gen() != gen && !sb_text_family_refresh());

    // A name nothing answers to draws the stock font, not whatever fontconfig falls back to.
    CHECK(set_family("No Such Family 123"));
    (void)sb_text_faces_load(&f);
    CHECK(memcmp(&f, &stock, sizeof(f)) == 0);
    CHECK(width(t, "iiii") == wi && width(t, "MMMM") == wm);
    CHECK(set_family("") && width(t, "iiii") == wi);
    CHECK(!sb_text_family_set((const uint8_t *)"a\0b", 3) && !sb_text_family_set(NULL, 200));
    gui2_linux_text_destroy(t);
    snprintf(sub, sizeof(sub), "%s/fontconfig/fonts.conf", dir); unlink(sub);
    snprintf(sub, sizeof(sub), "%s/fontconfig", dir); rmdir(sub); rmdir(dir);
    puts("omarchy_linux_test: ok");
    return 0;
}
