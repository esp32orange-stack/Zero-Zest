/* ZeroZest backend interface.
 * lib.c / player.c / bt.c are reference implementations of this header.
 * If you already have your own scanner/mpv/bluetooth modules, keep this header
 * and swap the .c files (or write thin adapters) - ui.c only talks to this API. */
#ifndef ZZ_BACKEND_H
#define ZZ_BACKEND_H
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/* ---------- library (scanner) ---------- */
typedef struct {
    char path[512];
    char title[128];
    char artist[96];
    char album[96];
} zz_track_t;
typedef enum { ZZ_GROUP_ALBUM = 0, ZZ_GROUP_ARTIST = 1 } zz_group_kind_t;

void zz_lib_scan_async(const char *root);          /* NULL => ~/Music, runs in a thread */
bool zz_lib_ready(void);                           /* true once the scan finished        */
int  zz_lib_count(void);
const zz_track_t *zz_lib_track(int i);
int  zz_lib_group_count(zz_group_kind_t k);
const char *zz_lib_group_name(zz_group_kind_t k, int g);
int  zz_lib_group_size(zz_group_kind_t k, int g);
const int *zz_lib_group_tracks(zz_group_kind_t k, int g); /* indices into zz_lib_track() */

/* ---------- player (mpv over JSON IPC, never blocks) ---------- */
typedef struct {
    double pos, dur;
    bool paused;
    bool idle;       /* nothing loaded            */
    bool eof;        /* edge: a track just ended  */
    bool connected;  /* IPC socket is up          */
} zz_player_state_t;

bool zz_player_start(void);
void zz_player_stop(void);
void zz_player_play(const char *path);
void zz_player_toggle_pause(void);
void zz_player_set_volume(int pct);                /* 0..100 */
void zz_player_poll(zz_player_state_t *st);        /* non-blocking, call every 250 ms */

/* ---------- bluetooth (bluetoothctl, worker threads) ---------- */
typedef struct {
    char mac[18];
    char name[64];
    bool paired, connected, connecting;
} zz_bt_dev_t;

void zz_bt_init(void);
void zz_bt_refresh_async(void);
void zz_bt_scan_async(void);
bool zz_bt_scanning(void);
int  zz_bt_snapshot(zz_bt_dev_t *out, int max);    /* paired first, then newly scanned */
void zz_bt_connect_async(const char *mac);
void zz_bt_disconnect_all_async(void);             /* => falls back to headphone jack  */

#ifdef __cplusplus
}
#endif
#endif
