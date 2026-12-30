// The desktop's look on a running panel: the glass tint and corner limit the views asked for,
// Hyprland's rounding, and a watch on Omarchy's current theme.
#include "shell_linux_internal.h"
#include "omarchy_linux.h"
#include "text_linux_family.h"
#include <errno.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <sys/inotify.h>
#include <unistd.h>

static _Atomic int      g_rounding = -1;      // Hyprland's last answer; -1 before one or elsewhere
static _Atomic bool     g_follow_wm = false;
static _Atomic bool     g_refresh_busy = false;
static _Atomic bool     g_refresh_again = false; // asked for while one was running
static _Atomic bool     g_watching = false;
static _Atomic uint64_t g_look_host = 0;

static void post_look(int32_t what) {
    uint64_t host = atomic_load(&g_look_host);
    if (host) gui2_linux_shell_post_menu(host, SWITCHBLADE_MENU_OMARCHY_CHANGED, what);
}

static void spawn_detached(void *(*fn)(void *), _Atomic bool *busy) {
    if (atomic_exchange(busy, true)) return;
    pthread_t th;
    if (pthread_create(&th, NULL, fn, NULL) != 0) {
        atomic_store(busy, false);
        return;
    }
    pthread_detach(th);
}

static bool refresh_once(void) {
    bool changed = sb_text_family_refresh();
    if (atomic_load(&g_follow_wm)) {
        char out[512] = { 0 };
        size_t n = gui2_linux_hypr_request("j/getoption decoration:rounding", out, sizeof(out) - 1u);
        // A request that failed says nothing new: keep the last answer.
        int rounding = n > 0 ? sb_omarchy_parse_rounding(out) : -1;
        if (rounding >= 0 && atomic_exchange(&g_rounding, rounding) != rounding) changed = true;
    }
    return changed;
}

static void *refresh_thread(void *arg) {
    (void)arg;
    do {
        while (atomic_exchange(&g_refresh_again, false)) {
            if (refresh_once()) post_look(SWITCHBLADE_OMARCHY_STYLE);
        }
        atomic_store(&g_refresh_busy, false);
        // Asked again between the last look and letting go: take the turn back unless someone has.
    } while (atomic_load(&g_refresh_again) && !atomic_exchange(&g_refresh_busy, true));
    return NULL;
}

// Omarchy swaps the theme directory, then writes theme.name last: that write is the one to act on.
static void *watch_thread(void *arg) {
    (void)arg;
    char dir[PATH_MAX];
    const char *home = getenv("HOME");
    int n = home && home[0] ? snprintf(dir, sizeof(dir), "%s/.local/state/omarchy/current", home) : 0;
    int fd = n > 0 && (size_t)n < sizeof(dir) ? inotify_init1(IN_CLOEXEC) : -1;
    if (fd >= 0 && inotify_add_watch(fd, dir, IN_CLOSE_WRITE | IN_MOVED_TO | IN_ONLYDIR) >= 0) {
        post_look(SWITCHBLADE_OMARCHY_THEME);
        _Alignas(struct inotify_event) char buf[4096];
        for (bool live = true; live; ) {
            ssize_t got = read(fd, buf, sizeof(buf));
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) break;
            bool named = false;
            for (char *p = buf; p < buf + got; ) {
                const struct inotify_event *ev = (const struct inotify_event *)p;
                // A queue overflow may have dropped the write, so read the theme again.
                if ((ev->mask & IN_Q_OVERFLOW) != 0u) named = true;
                if ((ev->mask & IN_IGNORED) != 0u) live = false;
                if (ev->len > 0u && strcmp(ev->name, "theme.name") == 0) named = true;
                p += sizeof(*ev) + ev->len;
            }
            if (named) post_look(SWITCHBLADE_OMARCHY_THEME);
        }
    }
    if (fd >= 0) close(fd);
    atomic_store(&g_watching, false); // the next summon tries again
    return NULL;
}

// Off the frame thread, and nothing to do unless a setting follows the desktop.
void sb_sh_look_refresh(LinuxShell *s, uint64_t host) {
    if (!s || (s->headless && !s->headless_daemon)) return;
    atomic_store(&g_look_host, host);
    spawn_detached(watch_thread, &g_watching);
    atomic_store(&g_refresh_again, true);
    spawn_detached(refresh_thread, &g_refresh_busy);
}

void sb_sh_look_apply(LinuxShell *s) {
    if (!s || !s->gpu) return;
    uint32_t gen = sb_text_family_gen();
    if (s->family_gen != gen) {
        // Letter tiles are drawn in the interface font: load it, then draw them again.
        float m[4];
        (void)gui2_linux_gpu_metrics(s->gpu, 16u * 16u, 0, m);
        if (s->family_gen != 0u) gui2_linux_gpu_invalidate_all_icons(s->gpu);
        s->family_gen = gen;
    }
    if (!s->has_glass) return;
    float limit = sb_style_corner_limit(s->glass.corner_radius, atomic_load(&g_rounding), s->ui_scale);
    gui2_linux_gpu_set_look(s->gpu, s->glass.tint_rgb, s->glass.appearance == GlassAppearance_Light, limit);
}

void sb_sh_look_set(LinuxShell *s, uint64_t host, const GlassKnobs *k) {
    bool follow = k->corner_radius < 0.0f;
    bool was = atomic_exchange(&g_follow_wm, follow);
    bool first = !s->has_glass;
    s->glass = *k;
    s->has_glass = true;
    sb_sh_look_apply(s);
    if (first || (follow && !was)) sb_sh_look_refresh(s, host);
}
