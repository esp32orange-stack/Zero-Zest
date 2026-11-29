#define _GNU_SOURCE
#include "zz_backend.h"
#include <ctype.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXDEV 24

static zz_bt_dev_t g_dev[MAXDEV];
static int g_n;
static char g_connecting[18];
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool g_scanning, g_refreshing;

static bool mac_ok(const char *m)
{
    if (strlen(m) != 17) return false;
    for (int i = 0; i < 17; i++) {
        if (i % 3 == 2) { if (m[i] != ':') return false; }
        else if (!isxdigit((unsigned char)m[i])) return false;
    }
    return true;
}

static int read_devices(const char *cmd, zz_bt_dev_t *out, int max)
{
    FILE *f = popen(cmd, "r");
    if (!f) return 0;
    char line[256];
    int n = 0;
    while (n < max && fgets(line, sizeof line, f)) {
        if (strncmp(line, "Device ", 7)) continue;
        char *mac = line + 7;
        if (strlen(mac) < 18 || mac[17] != ' ') continue;
        mac[17] = 0;
        if (!mac_ok(mac)) continue;
        char *name = mac + 18;
        name[strcspn(name, "\r\n")] = 0;
        memset(&out[n], 0, sizeof out[n]);
        snprintf(out[n].mac, sizeof out[n].mac, "%s", mac);
        snprintf(out[n].name, sizeof out[n].name, "%.63s", name);
        n++;
    }
    pclose(f);
    return n;
}

static bool in_list(const zz_bt_dev_t *l, int n, const char *mac)
{
    for (int i = 0; i < n; i++) if (!strcmp(l[i].mac, mac)) return true;
    return false;
}

static bool unnamed(const zz_bt_dev_t *d)       /* scanned devices whose "name" is just the MAC */
{
    char m[18];
    snprintf(m, sizeof m, "%.17s", d->mac);
    for (char *p = m; *p; p++) if (*p == ':') *p = '-';
    return !strcmp(m, d->name);
}

static void refresh_lists(void)
{
    zz_bt_dev_t all[MAXDEV], pr[MAXDEV], co[MAXDEV], out[MAXDEV];
    int na = read_devices("bluetoothctl devices 2>/dev/null", all, MAXDEV);
    int np = read_devices("bluetoothctl devices Paired 2>/dev/null", pr, MAXDEV);
    if (np == 0) np = read_devices("bluetoothctl paired-devices 2>/dev/null", pr, MAXDEV);
    int nc = read_devices("bluetoothctl devices Connected 2>/dev/null", co, MAXDEV);

    int n = 0;
    for (int i = 0; i < np && n < MAXDEV; i++) {
        out[n] = pr[i];
        out[n].paired = true;
        out[n].connected = in_list(co, nc, pr[i].mac);
        n++;
    }
    for (int i = 0; i < na && n < MAXDEV; i++) {
        if (in_list(pr, np, all[i].mac) || unnamed(&all[i])) continue;
        out[n] = all[i];
        out[n].connected = in_list(co, nc, all[i].mac);
        n++;
    }
    pthread_mutex_lock(&g_mu);
    memcpy(g_dev, out, sizeof(zz_bt_dev_t) * (size_t)n);
    g_n = n;
    pthread_mutex_unlock(&g_mu);
}

static void spawn(void *(*fn)(void *), void *arg)
{
    pthread_t th;
    if (pthread_create(&th, NULL, fn, arg) == 0) pthread_detach(th);
    else free(arg);
}

static void *refresh_thread(void *a) { (void)a; refresh_lists(); atomic_store(&g_refreshing, false); return NULL; }
static void *scan_thread(void *a)
{
    (void)a;
    int rc = system("bluetoothctl --timeout 8 scan on >/dev/null 2>&1");
    (void)rc;
    refresh_lists();
    atomic_store(&g_scanning, false);
    return NULL;
}

static void *connect_thread(void *arg)
{
    char *mac = arg, cmd[160];
    int rc;
    pthread_mutex_lock(&g_mu);
    snprintf(g_connecting, sizeof g_connecting, "%s", mac);
    bool paired = false;
    for (int i = 0; i < g_n; i++) if (!strcmp(g_dev[i].mac, mac)) paired = g_dev[i].paired;
    pthread_mutex_unlock(&g_mu);

    if (!paired) {
        snprintf(cmd, sizeof cmd, "bluetoothctl --timeout 20 pair %s >/dev/null 2>&1", mac);
        rc = system(cmd);
        snprintf(cmd, sizeof cmd, "bluetoothctl trust %s >/dev/null 2>&1", mac);
        rc = system(cmd);
    }
    snprintf(cmd, sizeof cmd, "bluetoothctl --timeout 15 connect %s >/dev/null 2>&1", mac);
    rc = system(cmd);
    (void)rc;
    pthread_mutex_lock(&g_mu);
    g_connecting[0] = 0;
    pthread_mutex_unlock(&g_mu);
    refresh_lists();
    free(mac);
    return NULL;
}

static void *disconnect_thread(void *a)
{
    (void)a;
    zz_bt_dev_t co[MAXDEV];
    int nc = read_devices("bluetoothctl devices Connected 2>/dev/null", co, MAXDEV);
    for (int i = 0; i < nc; i++) {
        char cmd[96];
        snprintf(cmd, sizeof cmd, "bluetoothctl disconnect %.17s >/dev/null 2>&1", co[i].mac);
        int rc = system(cmd);
        (void)rc;
    }
    refresh_lists();
    return NULL;
}

void zz_bt_init(void) { zz_bt_refresh_async(); }

void zz_bt_refresh_async(void)
{
    if (atomic_exchange(&g_refreshing, true)) return;
    spawn(refresh_thread, NULL);
}

void zz_bt_scan_async(void)
{
    if (atomic_exchange(&g_scanning, true)) return;
    spawn(scan_thread, NULL);
}

bool zz_bt_scanning(void) { return atomic_load(&g_scanning); }

int zz_bt_snapshot(zz_bt_dev_t *out, int max)
{
    pthread_mutex_lock(&g_mu);
    int n = g_n < max ? g_n : max;
    memcpy(out, g_dev, sizeof(zz_bt_dev_t) * (size_t)n);
    for (int i = 0; i < n; i++) out[i].connecting = g_connecting[0] && !strcmp(g_connecting, out[i].mac);
    pthread_mutex_unlock(&g_mu);
    return n;
}

void zz_bt_connect_async(const char *mac)
{
    if (!mac || !mac_ok(mac)) return;            /* MAC goes into a shell command: validate */
    char *copy = strdup(mac);
    if (copy) spawn(connect_thread, copy);
}

void zz_bt_disconnect_all_async(void) { spawn(disconnect_thread, NULL); }
