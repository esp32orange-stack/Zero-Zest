#define _GNU_SOURCE
#include "zz_backend.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define SOCK_PATH "/tmp/zerozest-mpv.sock"

static pid_t g_pid = -1;
static int g_fd = -1;
static char g_rx[4096];
static size_t g_rxn;
static zz_player_state_t g_st;
static bool g_eof;
static char g_pending[512];
static int g_vol = 70;

static void send_line(const char *s)
{
    if (g_fd < 0) return;
    ssize_t r = send(g_fd, s, strlen(s), MSG_DONTWAIT | MSG_NOSIGNAL);
    if (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK) { close(g_fd); g_fd = -1; g_st.connected = false; }
}

static void json_escape(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (; *in && o + 7 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '"' || c == '\\') { out[o++] = '\\'; out[o++] = (char)c; }
        else if (c < 0x20) { o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c); }
        else out[o++] = (char)c;
    }
    out[o] = 0;
}

static void load(const char *path)
{
    char esc[1100], cmd[1300];
    json_escape(path, esc, sizeof esc);
    snprintf(cmd, sizeof cmd, "{\"command\":[\"loadfile\",\"%s\",\"replace\"]}\n", esc);
    send_line(cmd);
    send_line("{\"command\":[\"set_property\",\"pause\",false]}\n");
    g_st.paused = false;
}

static void try_connect(void)
{
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    struct sockaddr_un a = {.sun_family = AF_UNIX};
    snprintf(a.sun_path, sizeof a.sun_path, "%s", SOCK_PATH);
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) { close(fd); return; }
    g_fd = fd;
    g_rxn = 0;
    g_st.connected = true;
    char cmd[64];
    snprintf(cmd, sizeof cmd, "{\"command\":[\"set_property\",\"volume\",%d]}\n", g_vol);
    send_line(cmd);
    if (g_pending[0]) { load(g_pending); g_pending[0] = 0; }
}

bool zz_player_start(void)
{
    unlink(SOCK_PATH);
    g_pid = fork();
    if (g_pid < 0) return false;
    if (g_pid == 0) {
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
        execlp("mpv", "mpv", "--no-video", "--idle=yes", "--force-window=no", "--no-terminal",
               "--input-ipc-server=" SOCK_PATH, "--volume=70", (char *)NULL);
        _exit(127);
    }
    g_st.idle = true;
    return true;
}

void zz_player_stop(void)
{
    if (g_fd >= 0) { close(g_fd); g_fd = -1; }
    if (g_pid > 0) { kill(g_pid, SIGTERM); waitpid(g_pid, NULL, 0); g_pid = -1; }
    unlink(SOCK_PATH);
}

void zz_player_play(const char *path)
{
    if (g_fd < 0) { snprintf(g_pending, sizeof g_pending, "%s", path); return; }
    load(path);
}

void zz_player_toggle_pause(void)
{
    send_line("{\"command\":[\"cycle\",\"pause\"]}\n");
    g_st.paused = !g_st.paused;      /* corrected by the next poll reply */
}

void zz_player_set_volume(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    g_vol = pct;
    char cmd[64];
    snprintf(cmd, sizeof cmd, "{\"command\":[\"set_property\",\"volume\",%d]}\n", pct);
    send_line(cmd);
}

static void parse_line(const char *line)
{
    if (strstr(line, "\"event\":\"end-file\"") && strstr(line, "\"reason\":\"eof\"")) { g_eof = true; return; }
    const char *rid = strstr(line, "\"request_id\":");
    if (!rid) return;
    int id = atoi(rid + 13);
    bool ok = strstr(line, "\"error\":\"success\"") != NULL;
    const char *d = strstr(line, "\"data\":");
    d = d ? d + 7 : NULL;
    switch (id) {
    case 1: g_st.pos = (ok && d) ? strtod(d, NULL) : 0; g_st.idle = !ok; break;
    case 2: g_st.dur = (ok && d) ? strtod(d, NULL) : 0; break;
    case 3: g_st.paused = ok && d && !strncmp(d, "true", 4); break;
    }
}

void zz_player_poll(zz_player_state_t *st)
{
    if (g_fd < 0) try_connect();
    if (g_fd >= 0) {
        for (;;) {
            if (g_rxn >= sizeof g_rx - 1) g_rxn = 0;           /* junk without newline */
            ssize_t r = recv(g_fd, g_rx + g_rxn, sizeof g_rx - 1 - g_rxn, MSG_DONTWAIT);
            if (r > 0) {
                g_rxn += (size_t)r;
                g_rx[g_rxn] = 0;
                char *nl;
                while ((nl = memchr(g_rx, '\n', g_rxn))) {
                    *nl = 0;
                    parse_line(g_rx);
                    size_t used = (size_t)(nl - g_rx) + 1;
                    memmove(g_rx, g_rx + used, g_rxn - used);
                    g_rxn -= used;
                    g_rx[g_rxn] = 0;
                }
                continue;
            }
            if (r == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {   /* mpv went away */
                close(g_fd); g_fd = -1; g_st.connected = false; g_st.idle = true;
            }
            break;
        }
    }
    /* fire-and-forget queries; replies are consumed on the next tick */
    send_line("{\"command\":[\"get_property\",\"time-pos\"],\"request_id\":1}\n");
    send_line("{\"command\":[\"get_property\",\"duration\"],\"request_id\":2}\n");
    send_line("{\"command\":[\"get_property\",\"pause\"],\"request_id\":3}\n");
    *st = g_st;
    st->eof = g_eof;
    g_eof = false;
}
