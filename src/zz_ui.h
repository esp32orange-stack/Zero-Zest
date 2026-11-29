#ifndef ZZ_UI_H
#define ZZ_UI_H
#include "lvgl.h"
/* Builds the 320x150 UI at y=20 (below the 20px system status bar).
 * `keyboard` is the keypad indev (SDL keyboard or evdev). */
void zz_ui_init(lv_indev_t *keyboard);
#endif
