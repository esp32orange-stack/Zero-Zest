#define _GNU_SOURCE
#include "zz_backend.h"
#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

typedef struct { char name[128]; int *idx; int n, cap; } grp_t;

static zz_track_t *g_tr;
static int g_n, g_cap;
static grp_t *g_grp[2];
static int g_gn[2], g_gcap[2];
static atomic_bool g_ready, g_started;
static char g_root[480];

static const char *EXT[] = {".mp3", ".flac", ".ogg", ".opus", ".wav", ".m4a", ".aac", ".wma", NULL};

static bool is_audio(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return false;
    for (int i = 0; EXT[i]; i++) if (!strcasecmp(dot, EXT[i])) return true;
    return false;
}

static void clean_title(const char *file, char *out, size_t cap)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%.255s", file);
    char *dot = strrchr(tmp, '.');
    if (dot) *dot = 0;
    char *p = tmp, *q = tmp;
    while (isdigit((unsigned char)*q)) q++;                 /* "01 - Song" -> "Song" */
    if (q != p && (*q == ' ' || *q == '.' || *q == '-' || *q == '_')) {
        while (*q == ' ' || *q == '.' || *q == '-' || *q == '_') q++;
        if (*q) p = q;
    }
    snprintf(out, cap, "%.127s", p);
}

/* Metadata comes from the path: ~/Music/<Artist>/<Album>/<NN - Title>.ext
 * (swap in taglib/ffprobe here if your scanner already extracts tags). */
static void add_track(const char *full, const char *rel)
{
    if (g_n == g_cap) {
        int nc = g_cap ? g_cap * 2 : 512;
        zz_track_t *t = realloc(g_tr, (size_t)nc * sizeof *t);
        if (!t) return;
        g_tr = t; g_cap = nc;
    }
    zz_track_t *t = &g_tr[g_n++];
    memset(t, 0, sizeof *t);
    snprintf(t->path, sizeof t->path, "%.511s", full);

    char tmp[512], *comp[16], *save = NULL;
    int nc = 0;
    snprintf(tmp, sizeof tmp, "%s", rel);
    for (char *p = strtok_r(tmp, "/", &save); p && nc < 16; p = strtok_r(NULL, "/", &save)) comp[nc++] = p;
    if (nc == 0) { g_n--; return; }

    const char *artist = "Unknown Artist", *album = "Unknown Album";
    if (nc >= 3) { artist = comp[0]; album = comp[1]; }
    else if (nc == 2) { album = comp[0]; }
    snprintf(t->artist, sizeof t->artist, "%s", artist);
    snprintf(t->album, sizeof t->album, "%s", album);
    clean_title(comp[nc - 1], t->title, sizeof t->title);
}

static void walk(const char *dir, const char *rel, int depth)
{
    if (depth > 8) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char full[1024], r[512];
        snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
        snprintf(r, sizeof r, "%s%s%s", rel, *rel ? "/" : "", e->d_name);
        struct stat st;
        if (stat(full, &st)) continue;
        if (S_ISDIR(st.st_mode)) walk(full, r, depth + 1);
        else if (S_ISREG(st.st_mode) && is_audio(e->d_name)) add_track(full, r);
    }
    closedir(d);
}

static int cmp_path(const void *a, const void *b)
{
    return strcmp(((const zz_track_t *)a)->path, ((const zz_track_t *)b)->path);
}

static void group_add(int k, const char *name, int ti)
{
    int g;
    for (g = 0; g < g_gn[k]; g++) if (!strcmp(g_grp[k][g].name, name)) break;
    if (g == g_gn[k]) {
        if (g_gn[k] == g_gcap[k]) {
            int nc = g_gcap[k] ? g_gcap[k] * 2 : 64;
            grp_t *x = realloc(g_grp[k], (size_t)nc * sizeof(grp_t));
            if (!x) return;
            g_grp[k] = x; g_gcap[k] = nc;
        }
        memset(&g_grp[k][g], 0, sizeof(grp_t));
        snprintf(g_grp[k][g].name, sizeof g_grp[k][g].name, "%s", name);
        g_gn[k]++;
    }
    grp_t *p = &g_grp[k][g];
    if (p->n == p->cap) {
        int nc = p->cap ? p->cap * 2 : 16;
        int *x = realloc(p->idx, (size_t)nc * sizeof(int));
        if (!x) return;
        p->idx = x; p->cap = nc;
    }
    p->idx[p->n++] = ti;
}

static void *scan_thread(void *arg)
{
    (void)arg;
    walk(g_root, "", 0);
    if (g_n > 1) qsort(g_tr, (size_t)g_n, sizeof *g_tr, cmp_path);
    for (int i = 0; i < g_n; i++) {
        group_add(ZZ_GROUP_ALBUM, g_tr[i].album, i);
        group_add(ZZ_GROUP_ARTIST, g_tr[i].artist, i);
    }
    atomic_store(&g_ready, true);
    return NULL;
}

void zz_lib_scan_async(const char *root)
{
    if (atomic_exchange(&g_started, true)) return;
    if (root) snprintf(g_root, sizeof g_root, "%s", root);
    else {
        const char *h = getenv("HOME");
        snprintf(g_root, sizeof g_root, "%s/Music", h ? h : "/root");
    }
    pthread_t th;
    if (pthread_create(&th, NULL, scan_thread, NULL) == 0) pthread_detach(th);
    else atomic_store(&g_ready, true);
}

bool zz_lib_ready(void) { return atomic_load(&g_ready); }
int zz_lib_count(void) { return zz_lib_ready() ? g_n : 0; }
const zz_track_t *zz_lib_track(int i) { return (zz_lib_ready() && i >= 0 && i < g_n) ? &g_tr[i] : NULL; }
int zz_lib_group_count(zz_group_kind_t k) { return zz_lib_ready() ? g_gn[k] : 0; }
const char *zz_lib_group_name(zz_group_kind_t k, int g) { return (zz_lib_ready() && g >= 0 && g < g_gn[k]) ? g_grp[k][g].name : ""; }
int zz_lib_group_size(zz_group_kind_t k, int g) { return (zz_lib_ready() && g >= 0 && g < g_gn[k]) ? g_grp[k][g].n : 0; }
const int *zz_lib_group_tracks(zz_group_kind_t k, int g) { return (zz_lib_ready() && g >= 0 && g < g_gn[k]) ? g_grp[k][g].idx : NULL; }
