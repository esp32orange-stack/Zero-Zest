#include "lvgl.h"
#include "zz_backend.h"
#include "zz_ui.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define SCR_W 320
#define SCR_H 170            /* 20px system status bar + 150px app canvas */

static volatile sig_atomic_t g_run = 1;
static void on_sig(int s) { (void)s; g_run = 0; }

#ifndef ZZ_SIM
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <string.h>
#include <sys/ioctl.h>

#define ZZ_BITS_PER_LONG (sizeof(unsigned long) * 8)

static int zz_has_key(const unsigned long *bits, int code)
{
    return (bits[code / ZZ_BITS_PER_LONG] >> (code % ZZ_BITS_PER_LONG)) & 1UL;
}

/* True if the evdev node looks like the Cardputer keyboard (has letter/nav keys). */
static int zz_is_keyboard(const char *path)
{
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return 0;
    unsigned long bits[KEY_MAX / ZZ_BITS_PER_LONG + 1];
    memset(bits, 0, sizeof bits);
    int ok = ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) >= 0 &&
             (zz_has_key(bits, KEY_ESC) || zz_has_key(bits, KEY_Z) || zz_has_key(bits, KEY_C) ||
              zz_has_key(bits, KEY_LEFT) || zz_has_key(bits, KEY_SPACE));
    close(fd);
    return ok;
}

/* Find the keyboard: ZZ_EVDEV wins, otherwise scan /dev/input/event* (event0 is not always it). */
static lv_indev_t *zz_create_keyboard(void)
{
    const char *forced = getenv("ZZ_EVDEV");
    if (forced && *forced) return lv_evdev_create(LV_INDEV_TYPE_KEYPAD, forced);

    DIR *dir = opendir("/dev/input");
    if (!dir) return NULL;
    lv_indev_t *kb = NULL;
    struct dirent *e;
    while (!kb && (e = readdir(dir)) != NULL) {
        if (strncmp(e->d_name, "event", 5) != 0) continue;
        char path[300];
        snprintf(path, sizeof path, "/dev/input/%s", e->d_name);
        if (zz_is_keyboard(path)) kb = lv_evdev_create(LV_INDEV_TYPE_KEYPAD, path);
    }
    closedir(dir);
    return kb;
}
#endif

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

int main(void)
{
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);

    lv_init();
    lv_tick_set_cb(tick_ms);

    lv_indev_t *kb;
#ifdef ZZ_SIM
    lv_sdl_window_create(SCR_W, SCR_H);
    kb = lv_sdl_keyboard_create();
    lv_obj_set_style_bg_color(lv_screen_active(), lv_color_black(), 0);
    /* stand-in for the launcher's status bar */
    lv_obj_t *sb = lv_obj_create(lv_screen_active());
    lv_obj_remove_style_all(sb);
    lv_obj_set_size(sb, SCR_W, 20);
    lv_obj_set_style_bg_opa(sb, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sb, lv_color_hex(0x000000), 0);
#else
    /* Replace with the template's display/input init if it provides one. */
    const char *fb = getenv("ZZ_FB");
    lv_display_t *d = lv_linux_fbdev_create();
    lv_linux_fbdev_set_file(d, fb ? fb : "/dev/fb0");
    kb = zz_create_keyboard();
#endif

    zz_player_start();
    zz_lib_scan_async(NULL);
    zz_bt_init();
    zz_ui_init(kb);

    while (g_run) {
        uint32_t ms = lv_timer_handler();
        if (ms < 2) ms = 2;
        if (ms > 33) ms = 33;
        usleep(ms * 1000);
    }
    zz_player_stop();
    return 0;
}
