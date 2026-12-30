// The interface font family on Linux: which file each text face opens, the `font_family` setting,
// and noticing that fontconfig changed underneath a running launcher.
#define _GNU_SOURCE
#include "gui2_linux.h"
#include "text_linux_family.h"
#include <fontconfig/fontconfig.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

int sb_text_fc_read_face_index(const FcPattern *pat);

static pthread_mutex_t  g_family_mu = PTHREAD_MUTEX_INITIALIZER;
static char             g_family[SB_TEXT_FAMILY_MAX + 1u]; // empty: the bundled Inter
static char             g_family_drawn[SB_TEXT_FAMILY_MAX + 1u] = "Inter";
static uint64_t         g_conf_sig;
static _Atomic uint32_t g_family_gen = 1u;

// ~/.config/fontconfig/fonts.conf as mtime and size. FcConfigUptoDate only watches files that
// existed when the config loaded, and `omarchy font set` creates this one the first time it runs.
static uint64_t user_conf_sig(void) {
    char path[1024];
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    int n = (xdg && xdg[0]) ? snprintf(path, sizeof(path), "%s/fontconfig/fonts.conf", xdg)
          : (home && home[0]) ? snprintf(path, sizeof(path), "%s/.config/fontconfig/fonts.conf", home) : 0;
    struct stat st;
    if (n <= 0 || (size_t)n >= sizeof(path) || stat(path, &st) != 0) return 0u;
    uint64_t ns = (uint64_t)st.st_mtim.tv_sec * 1000000000uLL + (uint64_t)st.st_mtim.tv_nsec;
    return (ns * 31u + (uint64_t)st.st_size) | 1u;
}

uint32_t sb_text_family_gen(void) { return atomic_load(&g_family_gen); }

bool sb_text_family_set(const uint8_t *name, uint64_t len) {
    if (len > SB_TEXT_FAMILY_MAX || (len > 0 && (!name || memchr(name, 0, (size_t)len)))) return false;
    pthread_mutex_lock(&g_family_mu);
    bool changed = strlen(g_family) != (size_t)len || (len > 0 && memcmp(g_family, name, (size_t)len) != 0);
    if (changed) {
        if (len > 0) memcpy(g_family, name, (size_t)len);
        g_family[len] = 0;
        g_conf_sig = 0;
    }
    pthread_mutex_unlock(&g_family_mu);
    if (changed) atomic_fetch_add(&g_family_gen, 1u);
    return changed;
}

void sb_text_family_drawn(char *out, size_t cap) {
    if (!out || cap == 0) return;
    pthread_mutex_lock(&g_family_mu);
    snprintf(out, cap, "%s", g_family_drawn);
    pthread_mutex_unlock(&g_family_mu);
}

// Called off the frame thread: stats every font directory, and reloads the config when one changed.
bool sb_text_family_refresh(void) {
    pthread_mutex_lock(&g_family_mu);
    bool custom = g_family[0] != 0;
    uint64_t was = g_conf_sig;
    pthread_mutex_unlock(&g_family_mu);
    if (!custom) return false;
    uint64_t now = user_conf_sig();
    if (now == was && FcConfigUptoDate(NULL)) return false;
    if (!FcInitReinitialize()) return false;
    pthread_mutex_lock(&g_family_mu);
    g_conf_sig = now;
    pthread_mutex_unlock(&g_family_mu);
    atomic_fetch_add(&g_family_gen, 1u);
    return true;
}

static bool match_file(FcPattern *pat, SbTextFace *out) {
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    if (!m) return false;
    FcChar8 *file = NULL;
    bool ok = FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch && file;
    if (ok) {
        int n = snprintf(out->path, sizeof(out->path), "%s", (const char *)file);
        ok = n > 0 && (size_t)n < sizeof(out->path);
        if (ok) out->index = sb_text_fc_read_face_index(m);
    }
    FcPatternDestroy(m);
    return ok;
}

static bool fc_find(const char *pat_str, SbTextFace *out) {
    FcPattern *pat = FcNameParse((const FcChar8 *)pat_str);
    if (!pat) return false;
    bool ok = match_file(pat, out);
    FcPatternDestroy(pat);
    return ok;
}

static FcPattern *family_pattern(const char *family, int weight, int slant) {
    FcPattern *pat = FcPatternCreate();
    if (!pat) return NULL;
    FcPatternAddString(pat, FC_FAMILY, (const FcChar8 *)family);
    FcPatternAddInteger(pat, FC_WEIGHT, weight);
    FcPatternAddInteger(pat, FC_SLANT, slant);
    FcPatternAddBool(pat, FC_SCALABLE, FcTrue);
    return pat;
}

static bool family_find(const char *family, int weight, int slant, SbTextFace *out) {
    FcPattern *pat = family_pattern(family, weight, slant);
    if (!pat) return false;
    bool ok = match_file(pat, out);
    FcPatternDestroy(pat);
    return ok;
}

// The installed family fontconfig answers `family` with. It answers anything, so a name that is
// neither installed nor one of its generic families is refused instead of drawing some other font.
static bool family_resolve(const char *family, char *drawn, size_t cap) {
    static const char *const generic[] = { "monospace", "sans-serif", "sans", "serif", "system-ui" };
    FcPattern *pat = family_pattern(family, FC_WEIGHT_REGULAR, FC_SLANT_ROMAN);
    if (!pat) return false;
    FcConfigSubstitute(NULL, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, pat, &res);
    FcPatternDestroy(pat);
    if (!m) return false;
    bool ok = false;
    for (size_t i = 0; i < sizeof(generic) / sizeof(generic[0]); i++) ok = ok || strcasecmp(generic[i], family) == 0;
    FcChar8 *name = NULL;
    for (int i = 0; !ok && FcPatternGetString(m, FC_FAMILY, i, &name) == FcResultMatch; i++) {
        ok = FcStrCmpIgnoreCase(name, (const FcChar8 *)family) == 0;
    }
    if (ok && FcPatternGetString(m, FC_FAMILY, 0, &name) == FcResultMatch) snprintf(drawn, cap, "%s", (const char *)name);
    FcPatternDestroy(m);
    return ok;
}

static bool try_bundled(const char *dir, const char *name, SbTextFace *out) {
    if (!dir[0]) return false;
    int n = snprintf(out->path, sizeof(out->path), "%s/fonts/%s", dir, name);
    out->index = 0;
    if (n > 0 && (size_t)n < sizeof(out->path) && access(out->path, R_OK) == 0) return true;
    out->path[0] = 0;
    return false;
}

static bool try_inter(const char *dir, const char *style, SbTextFace *out) {
    char name[64];
    snprintf(name, sizeof(name), "Inter-%s.otf", style);
    if (try_bundled(dir, name, out)) return true;
    snprintf(name, sizeof(name), "Inter-%s.ttf", style);
    return try_bundled(dir, name, out);
}

static void load_default(SbTextFaces *f) {
    // Check bundled fonts beside the executable (<exe_dir>/fonts/) first so bare Linux installs match macOS out of the box!
    char dir[512] = { 0 };
    ssize_t el = readlink("/proc/self/exe", dir, sizeof(dir) - 1);
    if (el > 0) {
        dir[el] = 0;
        char *sl = strrchr(dir, '/');
        if (sl) *sl = 0;
    }
    if (!try_inter(dir, "Regular", &f->sans_reg) && !fc_find("Inter,sans-serif:weight=regular", &f->sans_reg)) {
        (void)fc_find("sans-serif:weight=regular", &f->sans_reg);
    }
    if (!try_inter(dir, "Medium", &f->sans_med) && !fc_find("Inter,sans-serif:weight=medium", &f->sans_med)) f->sans_med = f->sans_reg;
    if (!try_inter(dir, "SemiBold", &f->sans_semi) && !fc_find("Inter,sans-serif:weight=semibold", &f->sans_semi) &&
        !fc_find("Inter,sans-serif:weight=bold", &f->sans_semi)) f->sans_semi = f->sans_reg;
    if (!try_inter(dir, "Bold", &f->sans_bold) && !fc_find("Inter,sans-serif:weight=bold", &f->sans_bold)) f->sans_bold = f->sans_semi;
    // Include generic monospace in the same pattern: FcFontMatch always succeeds and would
    // otherwise resolve a missing JetBrains Mono to the proportional sans-serif default.
    if (!try_bundled(dir, "JetBrainsMono-Regular.ttf", &f->mono_reg) &&
        !fc_find("JetBrains Mono,monospace:weight=regular", &f->mono_reg)) f->mono_reg = f->sans_reg;
    if (!try_inter(dir, "Italic", &f->sans_ital) && !fc_find("Inter:weight=regular:slant=italic", &f->sans_ital) &&
        !fc_find("sans-serif:weight=regular:slant=italic", &f->sans_ital)) f->sans_ital = f->sans_reg;
    if (!try_inter(dir, "MediumItalic", &f->sans_med_ital) && !fc_find("Inter:weight=medium:slant=italic", &f->sans_med_ital)) {
        f->sans_med_ital = f->sans_ital;
    }
    // Apple's New York is macOS-only; the system serif (Noto Serif, DejaVu Serif) stands in for it.
    if (!fc_find("serif:weight=regular", &f->serif_reg)) f->serif_reg = f->sans_reg;
    // Fontconfig answers the nearest weight, so a serif without a semibold resolves to its bold.
    if (!fc_find("serif:weight=semibold", &f->serif_bold)) f->serif_bold = f->serif_reg;
    if (!fc_find("serif:weight=regular:slant=italic", &f->serif_ital)) f->serif_ital = f->serif_reg;
    if (!fc_find("DejaVu Sans:weight=regular", &f->fallback_reg)) f->fallback_reg = f->sans_reg;
}

uint32_t sb_text_faces_load(SbTextFaces *f) {
    memset(f, 0, sizeof(*f));
    uint32_t gen = sb_text_family_gen();
    char family[SB_TEXT_FAMILY_MAX + 1u];
    pthread_mutex_lock(&g_family_mu);
    memcpy(family, g_family, sizeof(family));
    pthread_mutex_unlock(&g_family_mu);

    load_default(f);
    char drawn[SB_TEXT_FAMILY_MAX + 1u] = "Inter";
    SbTextFace reg = { 0 };
    if (family[0] && family_resolve(family, drawn, sizeof(drawn)) &&
        family_find(family, FC_WEIGHT_REGULAR, FC_SLANT_ROMAN, &reg)) {
        f->sans_reg = reg;
        if (!family_find(family, FC_WEIGHT_MEDIUM, FC_SLANT_ROMAN, &f->sans_med)) f->sans_med = reg;
        if (!family_find(family, FC_WEIGHT_DEMIBOLD, FC_SLANT_ROMAN, &f->sans_semi)) f->sans_semi = reg;
        if (!family_find(family, FC_WEIGHT_BOLD, FC_SLANT_ROMAN, &f->sans_bold)) f->sans_bold = f->sans_semi;
        if (!family_find(family, FC_WEIGHT_REGULAR, FC_SLANT_ITALIC, &f->sans_ital)) f->sans_ital = reg;
        if (!family_find(family, FC_WEIGHT_MEDIUM, FC_SLANT_ITALIC, &f->sans_med_ital)) f->sans_med_ital = f->sans_ital;
        if (strcasecmp(family, "monospace") == 0) {
            // Omarchy's font is the whole interface's: code and the serif headings follow it too.
            f->mono_reg = reg;
            f->serif_reg = reg;
            f->serif_bold = f->sans_semi;
            f->serif_ital = f->sans_ital;
        }
    }
    pthread_mutex_lock(&g_family_mu);
    memcpy(g_family_drawn, drawn, sizeof(g_family_drawn));
    pthread_mutex_unlock(&g_family_mu);
    return gen;
}
