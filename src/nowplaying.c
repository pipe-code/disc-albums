/* Pantalla de reproducción con tres vistas (se cambian deslizando de lado, como páginas):
 *   0. Controles: barra de progreso recta, título, artista y ⏮ ⏯ ⏭ sobre el disco oscurecido.
 *   1. Letra: la letra sincronizada (LRC) avanza sola, con la línea actual resaltada.
 *   2. Disco: solo la portada girando, nítida y sin oscurecer.
 * El fondo es la portada como un disco que ocupa toda la pantalla y gira despacio mientras suena.
 * Deslizar hacia abajo vuelve a la pantalla anterior. */
#include "app.h"
#include "i18n.h"
#include "player.h"
#include "scan.h"
#include "bt.h"
#include "i18n.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BG SCREEN_SIZE
#define RPM 2.5f                /* lento: a más velocidad mareaba */
#define DIM 0.42f
#define BAR_W 232
#define LYR_W 280
#define LYR_H 236
#define LYR_Y 64
#define AUDIO_LATENCY_MS 80     /* el audio que suena va ~80 ms detrás de lo ya enviado al DAC */

static lv_obj_t *scr, *prev_scr, *disc, *grp_ctrl, *grp_lyr, *dots[3], *chev;
static lv_obj_t *bar, *lbl_title, *lbl_artist, *lbl_pos, *lbl_dur, *ico_play;
static lv_obj_t *lyr_title, *lyr_box, *lyr_col, *lyr_empty;
static lv_obj_t *out_btn, *out_lbl, *ico_shuf, *ico_rep, *rep_one;
static int shown_out = -2, shown_shuf = -1, shown_rep = -1;
static lv_img_dsc_t bg_dim, bg_sharp;
static uint8_t *px_dim, *px_sharp;
static int shown_album = -1, shown_track = -1, dragging, view, last_pos = -1, last_dur = -1, last_state = -1;
static float angle;

/* ---- letra ---- */
static int nlines, cur_line = -2, synced;
static int *line_ms;
static lv_obj_t **line_lbl;

/* ---------- fondo ---------- */

static void blur(uint8_t *px, int n, int r)
{
    uint8_t *tmp = malloc((size_t)n * n * 4);
    for (int pass = 0; pass < 3; pass++)
        for (int dir = 0; dir < 2; dir++) {
            for (int y = 0; y < n; y++)
                for (int x = 0; x < n; x++)
                    for (int k = 0; k < 3; k++) {
                        int sum = 0, cnt = 0;
                        for (int d = -r; d <= r; d++) {
                            int xx = dir ? x : x + d, yy = dir ? y + d : y;
                            if (xx < 0 || yy < 0 || xx >= n || yy >= n) continue;
                            sum += px[(yy * n + xx) * 4 + k]; cnt++;
                        }
                        tmp[(y * n + x) * 4 + k] = (uint8_t)(sum / cnt);
                    }
            for (int i = 0; i < n * n; i++) memcpy(px + i * 4, tmp + i * 4, 3);
        }
    free(tmp);
}

/* portada (n×n, BGRA) → disco 360² (bilineal), con brillo k y agujero central */
static void render_disc(const uint8_t *src, int n, uint8_t *dst, float bright)
{
    const float R = BG / 2.0f, hole = 13.0f, label = 34.0f;
    for (int y = 0; y < BG; y++)
        for (int x = 0; x < BG; x++) {
            float sx = (x + 0.5f) * n / BG - 0.5f, sy = (y + 0.5f) * n / BG - 0.5f;
            int x0 = (int)sx, y0 = (int)sy;
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x0 > n - 2) x0 = n - 2;
            if (y0 > n - 2) y0 = n - 2;
            float fx = sx - x0, fy = sy - y0;
            if (fx < 0) fx = 0;
            if (fy < 0) fy = 0;
            const uint8_t *p = src + (y0 * n + x0) * 4;
            float dx = x + 0.5f - R, dy = y + 0.5f - R, r = sqrtf(dx * dx + dy * dy);
            float k = r < label ? bright * 0.6f : bright;
            uint8_t *d = dst + (y * BG + x) * 4;
            for (int ch = 0; ch < 3; ch++) {
                float v = p[ch] * (1 - fx) * (1 - fy) + p[4 + ch] * fx * (1 - fy)
                        + p[n * 4 + ch] * (1 - fx) * fy + p[n * 4 + 4 + ch] * fx * fy;
                d[ch] = r < hole ? 0 : (uint8_t)(v * k);
            }
            d[3] = 0xff;
        }
}

static void set_dsc(lv_img_dsc_t *d, uint8_t *px)
{
    d->header.cf = LV_IMG_CF_TRUE_COLOR;
    d->header.w = BG;
    d->header.h = BG;
    d->data_size = BG * BG * 4;
    d->data = px;
    lv_img_cache_invalidate_src(d);
}

/* Fondo rápido con la portada chica de la caché (168²): se ve al instante, algo pixelado. */
static void build_backgrounds(int album)
{
    const lv_img_dsc_t *c = lib_cover(album, 0);
    uint8_t *src = malloc(COVER_SIZE * COVER_SIZE * 4);
    if (c) memcpy(src, c->data, COVER_SIZE * COVER_SIZE * 4);
    else memset(src, 40, COVER_SIZE * COVER_SIZE * 4);
    if (!px_sharp) px_sharp = malloc(BG * BG * 4);
    if (!px_dim) px_dim = malloc(BG * BG * 4);
    render_disc(src, COVER_SIZE, px_sharp, 1.0f);          /* vista "disco": nítido */
    blur(src, COVER_SIZE, 1);
    render_disc(src, COVER_SIZE, px_dim, DIM);             /* vistas con texto: oscuro y difuso */
    free(src);
    set_dsc(&bg_sharp, px_sharp);
    set_dsc(&bg_dim, px_dim);
    lv_img_set_src(disc, view == 2 ? &bg_sharp : &bg_dim);
}

/* Fondo nítido: en otro hilo se lee la portada a 360² (de la caché o del FLAC, la primera vez)
 * y se arman los dos fondos; al terminar, refresh() los cambia por los rápidos. */
static struct {
    pthread_t th;
    int running, album;              /* álbum que se está preparando */
    volatile int done;
    char src[1800], bin[700];
    uint8_t *sharp, *dim;            /* resultado (o NULL si no hubo portada) */
} hq;

static void *hq_worker(void *arg)
{
    (void)arg;
    uint8_t *big = cover_big(hq.src, hq.bin, BG);
    if (big) {
        hq.sharp = malloc(BG * BG * 4);
        hq.dim = malloc(BG * BG * 4);
        render_disc(big, BG, hq.sharp, 1.0f);
        blur(big, BG, 2);
        render_disc(big, BG, hq.dim, DIM);
        free(big);
    }
    hq.done = 1;
    return NULL;
}

static void hq_start(int album)
{
    if (hq.running) return;                          /* refresh() lo vuelve a pedir al terminar el anterior */
    album_t *a = lib_get(album);
    int n; const track_t *t = lib_tracks(album, &n);
    if (!a || !app_music_root[0]) return;
    if (a->playlist) snprintf(hq.src, sizeof hq.src, "%s/Playlists/%s.jpg", app_music_root, a->album);
    else if (t && n > 0) snprintf(hq.src, sizeof hq.src, "%s/%s/%s", app_music_root, a->folder, t[0].file);
    else return;
    snprintf(hq.bin, sizeof hq.bin, "%s/covers/%s_big.bin", lib_dir(), a->id);
    hq.album = album; hq.done = 0; hq.sharp = hq.dim = NULL;
    if (pthread_create(&hq.th, NULL, hq_worker, NULL) == 0) hq.running = 1;
}

/* devuelve 1 si el fondo nítido del álbum ya está puesto */
static int hq_poll(int album)
{
    static int have = -1;
    if (hq.running && hq.done) {
        pthread_join(hq.th, NULL);
        hq.running = 0;
        if (hq.album == album && hq.sharp) {
            free(px_sharp); free(px_dim);
            px_sharp = hq.sharp; px_dim = hq.dim;
            set_dsc(&bg_sharp, px_sharp);
            set_dsc(&bg_dim, px_dim);
            lv_img_set_src(disc, view == 2 ? &bg_sharp : &bg_dim);
            have = album;
        } else { free(hq.sharp); free(hq.dim); if (hq.album == album) have = album; }   /* sin portada: queda la chica */
    }
    if (have != album && !hq.running) hq_start(album);
    return have == album;
}

/* ---------- letra ---------- */

static void clear_lyrics(void)
{
    if (lyr_col) lv_obj_clean(lyr_col);
    free(line_ms); free(line_lbl);
    line_ms = NULL; line_lbl = NULL; nlines = 0; cur_line = -2; synced = 0;
}

typedef struct { int ms; char *text; } lrc_line;
static int cmp_lrc(const void *a, const void *b) { return ((const lrc_line *)a)->ms - ((const lrc_line *)b)->ms; }

/* Lee la letra de la pista y arma las líneas. Formato LRC "[mm:ss.xx] texto" o texto plano. */
static void load_lyrics(int album, int track)
{
    clear_lyrics();
    album_t *a = lib_get(album);
    int n; const track_t *t = lib_tracks(album, &n);
    char *txt = NULL;
    if (a && t && track >= 0 && track < n && app_music_root[0]) {
        char path[1600];
        snprintf(path, sizeof path, "%s/%s/%s", app_music_root, a->folder, t[track].file);
        txt = flac_read_lyrics(path);
    }
    lrc_line *v = NULL; int cnt = 0, cap = 0, timed = 0;
    for (char *line = txt ? strtok(txt, "\n") : NULL; line; line = strtok(NULL, "\n")) {
        line[strcspn(line, "\r")] = 0;
        int stamps[8], ns = 0, mm, ss, cs = 0;
        char *p = line;
        while (*p == '[' && ns < 8) {
            char frac[8] = "";
            if (sscanf(p, "[%d:%d.%7[0-9]]", &mm, &ss, frac) >= 2) {
                cs = 0;
                for (int i = 0; i < 3; i++) cs = cs * 10 + (frac[i] >= '0' && frac[i] <= '9' ? frac[i] - '0' : 0);
                stamps[ns++] = (mm * 60 + ss) * 1000 + cs;
            }
            char *e = strchr(p, ']');
            if (!e) break;
            p = e + 1;
        }
        while (*p == ' ') p++;
        if (ns) timed = 1;
        if (!*p) continue;                                    /* líneas vacías (pausas instrumentales) */
        for (int i = 0; i < (ns ? ns : 1); i++) {
            if (cnt == cap) { cap = cap ? cap * 2 : 64; v = realloc(v, cap * sizeof *v); }
            v[cnt].ms = ns ? stamps[i] : cnt;
            v[cnt].text = p;
            cnt++;
        }
    }
    synced = timed;
    if (timed) qsort(v, cnt, sizeof *v, cmp_lrc);
    nlines = cnt;
    line_ms = malloc((cnt ? cnt : 1) * sizeof *line_ms);
    line_lbl = malloc((cnt ? cnt : 1) * sizeof *line_lbl);
    for (int i = 0; i < cnt; i++) {
        lv_obj_t *l = lv_label_create(lyr_col);
        lv_label_set_text(l, v[i].text);
        lv_obj_set_width(l, LYR_W);
        lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(l, font_list, 0);
        lv_obj_set_style_text_color(l, lv_color_white(), 0);
        lv_obj_set_style_text_opa(l, timed ? LV_OPA_40 : LV_OPA_80, 0);
        line_ms[i] = v[i].ms;
        line_lbl[i] = l;
    }
    free(v); free(txt);
    if (cnt == 0) lv_obj_clear_flag(lyr_empty, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(lyr_empty, LV_OBJ_FLAG_HIDDEN);
    lv_obj_scroll_to_y(lyr_box, 0, LV_ANIM_OFF);
    if (synced) {
        lv_obj_clear_flag(lyr_box, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_top(lyr_col, LYR_H / 2, 0);      /* permite centrar la primera y la última línea */
        lv_obj_set_style_pad_bottom(lyr_col, LYR_H / 2, 0);
    } else {
        lv_obj_add_flag(lyr_box, LV_OBJ_FLAG_SCROLLABLE);    /* texto sin tiempos: se desplaza con el dedo */
        lv_obj_set_style_pad_top(lyr_col, 10, 0);
        lv_obj_set_style_pad_bottom(lyr_col, 60, 0);
    }
    lv_obj_set_y(lyr_col, 0);
}

static void anim_y(void *obj, int32_t v) { lv_obj_set_y(obj, v); }

static void update_lyrics(int pos_ms)
{
    if (!synced || nlines == 0) return;
    int t = pos_ms - AUDIO_LATENCY_MS, idx = -1;
    for (int i = 0; i < nlines; i++) { if (line_ms[i] <= t) idx = i; else break; }
    if (idx == cur_line) return;
    if (cur_line >= 0 && cur_line < nlines) lv_obj_set_style_text_opa(line_lbl[cur_line], LV_OPA_40, 0);
    cur_line = idx;
    int focus = idx < 0 ? 0 : idx;
    if (idx >= 0) lv_obj_set_style_text_opa(line_lbl[idx], LV_OPA_COVER, 0);
    lv_obj_update_layout(lyr_col);
    /* la y de la línea no incluye el relleno superior de la columna */
    int target = LYR_H / 2 - (lv_obj_get_style_pad_top(lyr_col, 0) + lv_obj_get_y(line_lbl[focus])
                              + lv_obj_get_height(line_lbl[focus]) / 2);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, lyr_col);
    lv_anim_set_values(&a, lv_obj_get_y(lyr_col), target);
    lv_anim_set_time(&a, 280);
    lv_anim_set_exec_cb(&a, anim_y);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

/* ---------- vistas ---------- */

static void set_view(int v)
{
    if (v < 0 || v > 2) return;
    view = v;
    if (v == 0) lv_obj_clear_flag(grp_ctrl, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(grp_ctrl, LV_OBJ_FLAG_HIDDEN);
    if (v == 1) lv_obj_clear_flag(grp_lyr, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(grp_lyr, LV_OBJ_FLAG_HIDDEN);
    if (v == 2) lv_obj_add_flag(chev, LV_OBJ_FLAG_HIDDEN); else lv_obj_clear_flag(chev, LV_OBJ_FLAG_HIDDEN);
    if (px_dim) lv_img_set_src(disc, v == 2 ? &bg_sharp : &bg_dim);
    lv_img_set_antialias(disc, v == 2);
    for (int i = 0; i < 3; i++)
        lv_obj_set_style_bg_opa(dots[i], i == v ? LV_OPA_90 : LV_OPA_30, 0);
    cur_line = -2;                                   /* recentrar la letra al volver a esa vista */
}

/* ---------- actualización ---------- */

static void fmt_time(char *buf, size_t n, int s) { snprintf(buf, n, "%d:%02d", s / 60, s % 60); }

static void refresh(void)
{
    player_info pi; player_get(&pi);
    if (pi.album < 0) return;
    if (pi.album != shown_album) { build_backgrounds(pi.album); shown_album = pi.album; shown_track = -1; }
    hq_poll(pi.album);
    if (pi.track != shown_track) {
        int n; const track_t *t = lib_tracks(pi.album, &n);
        album_t *a = lib_get(pi.album);
        const char *title = (t && pi.track >= 0 && pi.track < n) ? t[pi.track].title : "";
        lv_label_set_text(lbl_title, title);
        lv_label_set_text(lyr_title, title);
        /* en playlists, el artista de cada canción; en álbumes, el del álbum */
        const char *art = a ? a->artist : "";
        if (a && a->playlist && t && pi.track >= 0 && pi.track < n && t[pi.track].artist[0]) art = t[pi.track].artist;
        lv_label_set_text(lbl_artist, art);
        shown_track = pi.track;
        load_lyrics(pi.album, pi.track);
    }
    char b[16];
    if (!dragging) {
        if (pi.dur != last_dur) { lv_slider_set_range(bar, 0, pi.dur > 0 ? pi.dur : 1); fmt_time(b, sizeof b, pi.dur); lv_label_set_text(lbl_dur, b); last_dur = pi.dur; }
        if (pi.pos != last_pos) { lv_slider_set_value(bar, pi.pos, LV_ANIM_OFF); fmt_time(b, sizeof b, pi.pos); lv_label_set_text(lbl_pos, b); last_pos = pi.pos; }
    }
    if ((int)pi.state != last_state) {
        lv_label_set_text(ico_play, pi.state == PL_PLAYING ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        last_state = pi.state;
    }
    if (pi.shuffle != shown_shuf) {
        lv_obj_set_style_text_color(ico_shuf, lv_color_hex(pi.shuffle ? 0xf2c14e : 0xffffff), 0);
        lv_obj_set_style_text_opa(ico_shuf, pi.shuffle ? LV_OPA_COVER : LV_OPA_50, 0);
        shown_shuf = pi.shuffle;
    }
    if (pi.repeat != shown_rep) {
        lv_obj_set_style_text_color(ico_rep, lv_color_hex(pi.repeat ? 0xf2c14e : 0xffffff), 0);
        lv_obj_set_style_text_opa(ico_rep, pi.repeat ? LV_OPA_COVER : LV_OPA_50, 0);
        if (pi.repeat == REPEAT_ONE) lv_obj_clear_flag(rep_one, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(rep_one, LV_OBJ_FLAG_HIDDEN);
        shown_rep = pi.repeat;
    }
    if (view == 1) update_lyrics(pi.pos_ms);

    /* píldora de salida: "Cable" o el nombre del dispositivo Bluetooth */
    bt_status bs; bt_get(&bs);
    int out_key = player_output_is_bt() ? (int)(bs.version & 0x7fffffff) : -1;
    if (out_key != shown_out) {
        shown_out = out_key;
        const char *name = tr(S_OUT_WIRED_SHORT);
        if (out_key >= 0) {
            name = "Bluetooth";
            for (int i = 0; i < bs.ndevs; i++) if (!strcmp(bs.devs[i].addr, bs.link)) name = bs.devs[i].name;
        }
        lv_label_set_text_fmt(out_lbl, "%s  %s", out_key >= 0 ? LV_SYMBOL_BLUETOOTH : LV_SYMBOL_AUDIO, name);
    }
}

static void refresh_cb(lv_timer_t *t) { (void)t; if (lv_scr_act() == scr) refresh(); }

static void spin_cb(lv_timer_t *t)
{
    (void)t;
    static uint32_t prev;
    uint32_t now = lv_tick_get();
    float dt = prev ? (now - prev) / 1000.f : 0;
    prev = now;
    if (lv_scr_act() != scr) return;
    player_info pi; player_get(&pi);
    if (pi.state != PL_PLAYING) return;
    angle = fmodf(angle + RPM * 6.0f * dt, 360.0f);
    lv_img_set_angle(disc, (int16_t)(angle * 10));
}

/* ---------- eventos ---------- */

static void go_back(void)
{
    lv_scr_load_anim(prev_scr ? prev_scr : lv_scr_act(), LV_SCR_LOAD_ANIM_MOVE_BOTTOM, 220, 0, false);
}

static void gesture_cb(lv_event_t *e)
{
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_get_act());
    if (d == LV_DIR_BOTTOM) go_back();
    else if (d == LV_DIR_LEFT) set_view(view + 1);       /* pasar a la siguiente vista */
    else if (d == LV_DIR_RIGHT) set_view(view - 1);      /* volver a la anterior */
}

static void out_cb(lv_event_t *e) { output_screen_open(); }

static void play_cb(lv_event_t *e)
{
    player_info pi; player_get(&pi);
    if (pi.state == PL_STOPPED && pi.album >= 0) player_play_album(pi.album, PLAYER_FROM_START);
    else player_toggle();
    refresh();
}
static void prev_cb(lv_event_t *e) { player_prev(); refresh(); }
static void shuf_cb(lv_event_t *e) { player_info pi; player_get(&pi); player_set_shuffle(!pi.shuffle); refresh(); }
/* repetir: apagado → álbum → canción → apagado */
static void rep_cb(lv_event_t *e) { player_info pi; player_get(&pi); player_set_repeat((pi.repeat + 1) % 3); refresh(); }
static void next_cb(lv_event_t *e) { player_next(); refresh(); }

static void bar_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) dragging = 1;
    else if (c == LV_EVENT_VALUE_CHANGED && dragging) {
        char b[16]; fmt_time(b, sizeof b, lv_slider_get_value(bar)); lv_label_set_text(lbl_pos, b);
    } else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) {
        if (dragging) player_seek(lv_slider_get_value(bar));
        dragging = 0; last_pos = -1;
        refresh();
    }
}

/* ---------- construcción ---------- */

static lv_obj_t *layer(void)
{
    lv_obj_t *o = lv_obj_create(scr);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}

static lv_obj_t *make_btn(lv_obj_t *parent, int x, int y, int size, const char *sym, int filled, lv_event_cb_t cb, lv_obj_t **icon)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, size, size);
    lv_obj_align(b, LV_ALIGN_TOP_MID, x, y);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0xf2f2f6), 0);
    lv_obj_set_style_bg_opa(b, filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(b, filled ? LV_OPA_70 : LV_OPA_20, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, sym);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_24, 0);
    lv_obj_set_style_text_color(l, filled ? lv_color_hex(0x111114) : lv_color_white(), 0);
    lv_obj_center(l);
    if (icon) *icon = l;
    return b;
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *f, uint32_t color, int w, int y, lv_label_long_mode_t mode)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    if (w) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, mode);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

static void create(void)
{
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);

    disc = lv_img_create(scr);
    lv_obj_set_size(disc, BG, BG);
    lv_obj_set_pos(disc, 0, 0);
    lv_img_set_pivot(disc, BG / 2, BG / 2);
    lv_img_set_antialias(disc, false);
    lv_obj_clear_flag(disc, LV_OBJ_FLAG_CLICKABLE);

    chev = lv_label_create(scr);
    lv_label_set_text(chev, LV_SYMBOL_DOWN);
    lv_obj_set_style_text_font(chev, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(chev, lv_color_hex(0xb0b0ba), 0);
    lv_obj_align(chev, LV_ALIGN_TOP_MID, 0, 16);

    /* vista 0: controles */
    grp_ctrl = layer();
    bar = lv_slider_create(grp_ctrl);
    lv_obj_set_size(bar, BAR_W, 4);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 128);
    lv_obj_set_ext_click_area(bar, 16);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_color(bar, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_30, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(bar, 4, LV_PART_KNOB);
    lv_obj_add_event_cb(bar, bar_cb, LV_EVENT_ALL, NULL);
    lbl_pos = text(grp_ctrl, font_small, 0xc8c8d0, 0, 140, 0);
    lv_obj_align(lbl_pos, LV_ALIGN_TOP_MID, -BAR_W / 2 + 14, 140);
    lbl_dur = text(grp_ctrl, font_small, 0xc8c8d0, 0, 140, 0);
    lv_obj_align(lbl_dur, LV_ALIGN_TOP_MID, BAR_W / 2 - 14, 140);
    lbl_title = text(grp_ctrl, font_title, 0xffffff, 268, 166, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lbl_artist = text(grp_ctrl, font_body, 0xd0d0d8, 250, 193, LV_LABEL_LONG_DOT);
    make_btn(grp_ctrl, -74, 234, 48, LV_SYMBOL_PREV, 0, prev_cb, NULL);
    make_btn(grp_ctrl, 0, 230, 56, LV_SYMBOL_PAUSE, 1, play_cb, &ico_play);
    make_btn(grp_ctrl, 74, 234, 48, LV_SYMBOL_NEXT, 0, next_cb, NULL);
    /* shuffle: dorado cuando está activo */
    lv_obj_t *sb = make_btn(grp_ctrl, -128, 240, 36, LV_SYMBOL_SHUFFLE, 0, shuf_cb, &ico_shuf);
    lv_obj_set_style_text_font(ico_shuf, &lv_font_montserrat_20, 0);
    lv_obj_set_ext_click_area(sb, 6);
    /* repetir: dorado = el álbum; con un "1" = la canción */
    lv_obj_t *rb = make_btn(grp_ctrl, 128, 240, 36, LV_SYMBOL_LOOP, 0, rep_cb, &ico_rep);
    lv_obj_set_style_text_font(ico_rep, &lv_font_montserrat_20, 0);
    lv_obj_set_ext_click_area(rb, 6);
    rep_one = lv_obj_create(rb);
    lv_obj_remove_style_all(rep_one);
    lv_obj_set_size(rep_one, 14, 14);
    lv_obj_set_style_radius(rep_one, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(rep_one, lv_color_hex(0xf2c14e), 0);
    lv_obj_set_style_bg_opa(rep_one, LV_OPA_COVER, 0);
    lv_obj_align(rep_one, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_clear_flag(rep_one, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *one = lv_label_create(rep_one);
    lv_label_set_text(one, "1");
    lv_obj_set_style_text_font(one, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(one, lv_color_hex(0x111114), 0);
    lv_obj_center(one);

    /* salida de audio (cable / Bluetooth) */
    out_btn = lv_obj_create(grp_ctrl);
    lv_obj_remove_style_all(out_btn);
    lv_obj_set_size(out_btn, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_pad_hor(out_btn, 14, 0);
    lv_obj_align(out_btn, LV_ALIGN_TOP_MID, 0, 56);
    lv_obj_set_style_radius(out_btn, 15, 0);
    lv_obj_set_style_bg_color(out_btn, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(out_btn, LV_OPA_40, 0);
    lv_obj_set_style_bg_opa(out_btn, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_flag(out_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(out_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(out_btn, 8);
    lv_obj_add_event_cb(out_btn, out_cb, LV_EVENT_CLICKED, NULL);
    out_lbl = lv_label_create(out_btn);
    lv_obj_set_style_text_font(out_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(out_lbl, lv_color_hex(0xe0e0e6), 0);
    lv_label_set_text(out_lbl, "");
    lv_obj_center(out_lbl);

    /* vista 1: letra */
    grp_lyr = layer();
    lyr_title = text(grp_lyr, font_small, 0xb8b8c2, 220, 38, LV_LABEL_LONG_DOT);
    lyr_box = lv_obj_create(grp_lyr);
    lv_obj_remove_style_all(lyr_box);
    lv_obj_set_size(lyr_box, LYR_W + 10, LYR_H);
    lv_obj_align(lyr_box, LV_ALIGN_TOP_MID, 0, LYR_Y);
    lv_obj_clear_flag(lyr_box, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scrollbar_mode(lyr_box, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(lyr_box, LV_DIR_VER);
    lyr_col = lv_obj_create(lyr_box);
    lv_obj_remove_style_all(lyr_col);
    lv_obj_set_width(lyr_col, LYR_W);
    lv_obj_set_height(lyr_col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(lyr_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(lyr_col, 12, 0);
    lv_obj_align(lyr_col, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_clear_flag(lyr_col, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lyr_empty = text(grp_lyr, font_body, 0xb8b8c2, 0, 170, 0);
    lv_label_set_text(lyr_empty, tr(S_NO_LYRICS));
    lv_obj_align(lyr_empty, LV_ALIGN_CENTER, 0, 0);

    /* indicador de vista */
    for (int i = 0; i < 3; i++) {
        dots[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(dots[i]);
        lv_obj_set_size(dots[i], 6, 6);
        lv_obj_set_style_radius(dots[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dots[i], lv_color_white(), 0);
        lv_obj_align(dots[i], LV_ALIGN_TOP_MID, (i - 1) * 14, 330);
        lv_obj_clear_flag(dots[i], LV_OBJ_FLAG_CLICKABLE);
    }
    set_view(0);

    lv_timer_create(refresh_cb, 100, NULL);
    lv_timer_create(spin_cb, 33, NULL);               /* ~30 cuadros por segundo: con 10 el giro se veía a saltos */
}

void nowplaying_open(void)
{
    if (!scr) create();
    if (lv_scr_act() == scr) return;
    prev_scr = lv_scr_act();
    last_pos = last_dur = last_state = shown_shuf = shown_rep = -1;
    cur_line = -2;
    refresh();
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_MOVE_TOP, 240, 0, false);
}

int nowplaying_is_open(void) { return scr && lv_scr_act() == scr; }

void nowplaying_back(void) { go_back(); }

void nowplaying_forget_screen(lv_obj_t *s) { if (prev_scr == s) prev_scr = NULL; }
