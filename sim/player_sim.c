/* Reproductor simulado para el Mac: no suena, pero avanza el tiempo y cambia de pista igual que el real. */
#include "../src/player.h"
#include "../src/app.h"
#include "../src/queue.h"
#include <stdio.h>

static player_info info = { .state = PL_STOPPED, .album = -1, .track = -1, .volume = 30 };
static uint32_t last;

static int dur_of(int album, int track)
{
    int n; const track_t *t = lib_tracks(album, &n);
    int m = 0, s = 0;
    if (t && track >= 0 && track < n) sscanf(t[track].duration, "%d:%d", &m, &s);
    return m * 60 + s;
}

static void tick(lv_timer_t *t)
{
    (void)t;
    uint32_t now = lv_tick_get();
    static uint32_t acc;
    if (info.state == PL_PLAYING) acc += now - last;
    last = now;
    while (acc >= 1000) {
        acc -= 1000;
        if (++info.pos >= info.dur) {
            int nx = info.repeat == REPEAT_ONE ? info.track : queue_after(info.track);
            if (nx < 0 && info.repeat == REPEAT_ALL) nx = queue_restart(info.ntracks, info.shuffle);
            if (nx >= 0) { info.track = nx; info.pos = 0; info.dur = dur_of(info.album, info.track); }
            else { info.state = PL_STOPPED; info.pos = 0; }
        }
    }
    info.pos_ms = info.pos * 1000 + (int)acc;
}

void player_init(const char *m, const char *s) { (void)m; (void)s; last = lv_tick_get(); lv_timer_create(tick, 100, NULL); }

static void start(int album, int track)
{
    int n; lib_tracks(album, &n);
    info.album = album; info.ntracks = n; info.track = track;
    info.pos = 0; info.pos_ms = 0; info.dur = dur_of(album, track); info.state = PL_PLAYING;
    printf("▶ %s — pista %d\n", lib_get(album)->album, track + 1);
}

void player_play_album(int album, int track)
{
    int n; lib_tracks(album, &n);
    if (track < 0) track = info.shuffle ? queue_random_start(n) : 0;
    queue_build(n, track, info.shuffle);
    start(album, track);
}

void player_set_repeat(int mode) { info.repeat = mode; printf("repetir: %d\n", mode); }

void player_set_shuffle(int on)
{
    on = on != 0;
    if (on != info.shuffle && info.album >= 0) queue_build(info.ntracks, info.track, on);
    info.shuffle = on;
    printf("shuffle: %d\n", on);
}

void player_toggle(void)
{
    if (info.state == PL_PLAYING) info.state = PL_PAUSED;
    else if (info.state == PL_PAUSED) info.state = PL_PLAYING;
}

void player_next(void)
{
    int nx = info.album >= 0 ? queue_after(info.track) : -1;
    if (nx < 0 && info.album >= 0 && info.repeat == REPEAT_ALL) nx = queue_restart(info.ntracks, info.shuffle);
    if (nx >= 0) start(info.album, nx);
}

void player_prev(void)
{
    if (info.album < 0) return;
    int pv = queue_before(info.track);
    if (info.pos > 3 || pv < 0) info.pos = 0;
    else start(info.album, pv);
}

void player_seek(int s) { if (info.state != PL_STOPPED) { info.pos = s < 0 ? 0 : s > info.dur ? info.dur : s; info.pos_ms = info.pos * 1000; } }
void player_set_volume(int v) { info.volume = v < 0 ? 0 : v > 100 ? 100 : v; }
void player_get(player_info *out) { *out = info; }
void player_shutdown(void) {}

static char out_addr[18];
void player_set_output(const char *a) { snprintf(out_addr, sizeof out_addr, "%s", a ? a : ""); printf("salida: %s\n", out_addr[0] ? out_addr : "cable"); }
int player_output_is_bt(void) { return out_addr[0] != 0; }
