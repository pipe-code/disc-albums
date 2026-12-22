#include "app.h"
#include "i18n.h"
#include "scan.h"
#include "player.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

const lv_font_t *font_title, *font_body, *font_small, *font_list;
char app_music_root[512];

/* En el Disc existe SourceHanSans (latín con acentos + CJK). En el Mac usamos una fuente del sistema. */
static const char *font_paths[] = {
    "/usr/project/config/fonts/SourceHanSans-Regular.ttc",
    "/System/Library/Fonts/HelveticaNeue.ttc",
    "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    NULL,
};

static const lv_font_t *ft(const char *path, int size, int bold, const lv_font_t *fallback)
{
    if (!path) return fallback;
    lv_ft_info_t info = { .name = path, .weight = size, .style = bold ? FT_FONT_STYLE_BOLD : FT_FONT_STYLE_NORMAL };
    return lv_ft_font_init(&info) ? info.font : fallback;
}

void fonts_init(void)
{
    const char *path = NULL;
    for (int i = 0; font_paths[i]; i++)
        if (access(font_paths[i], R_OK) == 0) { path = font_paths[i]; break; }
    if (!path) fprintf(stderr, "Sin fuente TrueType: se usa Montserrat (sin acentos)\n");
    font_title = ft(path, 20, 1, &lv_font_montserrat_20);
    font_body = ft(path, 15, 0, &lv_font_montserrat_14);
    font_list = ft(path, 16, 0, &lv_font_montserrat_14);
    font_small = ft(path, 13, 0, &lv_font_montserrat_12);
}

static void show_library(const char *cache)
{
    int n = lib_load(cache);
    printf("%d álbumes cargados de %s\n", n, cache);
    coverflow_create();
    coverflow_show();
}

void app_create(const char *data_root)
{
    fonts_init();
    char settings[600];
    snprintf(settings, sizeof settings, "%s/settings.txt", data_root);
    i18n_init(settings);
    player_init(data_root, settings);
    show_library(data_root);
}

/* ---- volumen y botón Play ---- */

static lv_obj_t *vol_box, *vol_bar, *vol_lbl;
static lv_timer_t *vol_timer;

static void vol_hide(lv_timer_t *t) { (void)t; lv_obj_add_flag(vol_box, LV_OBJ_FLAG_HIDDEN); }

void app_show_volume(int pct)
{
    if (!vol_box) {
        vol_box = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(vol_box);
        lv_obj_set_size(vol_box, 150, 64);
        lv_obj_center(vol_box);
        lv_obj_set_style_bg_color(vol_box, lv_color_hex(0x202026), 0);
        lv_obj_set_style_bg_opa(vol_box, LV_OPA_90, 0);
        lv_obj_set_style_radius(vol_box, 16, 0);
        vol_lbl = lv_label_create(vol_box);
        lv_obj_set_style_text_font(vol_lbl, font_body, 0);
        lv_obj_set_style_text_color(vol_lbl, lv_color_white(), 0);
        lv_obj_align(vol_lbl, LV_ALIGN_TOP_MID, 0, 10);
        vol_bar = lv_bar_create(vol_box);
        lv_obj_set_size(vol_bar, 110, 6);
        lv_obj_align(vol_bar, LV_ALIGN_BOTTOM_MID, 0, -14);
        lv_obj_set_style_bg_color(vol_bar, lv_color_hex(0x3a3a44), LV_PART_MAIN);
        lv_obj_set_style_bg_color(vol_bar, lv_color_hex(0xf0f0f4), LV_PART_INDICATOR);
        vol_timer = lv_timer_create(vol_hide, 1400, NULL);
    }
    char t[48]; snprintf(t, sizeof t, tr(S_VOLUME), pct);
    lv_label_set_text(vol_lbl, t);
    lv_bar_set_value(vol_bar, pct, LV_ANIM_OFF);
    lv_obj_clear_flag(vol_box, LV_OBJ_FLAG_HIDDEN);
    lv_timer_reset(vol_timer);
}

void app_volume_step(int delta)
{
    player_info pi; player_get(&pi);
    int v = pi.volume + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    player_set_volume(v);
    app_show_volume(v);
}

/* Play: una pulsación pausa/reanuda; dos rápidas pasan a la siguiente canción */
void app_play_key(void)
{
    static uint32_t last;
    uint32_t now = lv_tick_get();
    player_info pi; player_get(&pi);
    if (pi.album < 0) return;
    if (last && now - last < 450) {
        if (pi.state == PL_PAUSED) player_toggle();   /* deshacer la pausa de la primera pulsación */
        player_next();
        last = 0;
        return;
    }
    last = now;
    if (pi.state == PL_STOPPED) player_play_album(pi.album, PLAYER_FROM_START);
    else player_toggle();
}

/* ---- escaneo de la tarjeta con pantalla de progreso ---- */

static struct {
    pthread_t thread;
    char music[512], cache[512];
    atomic_int done, total, finished;
    char current[256];
    pthread_mutex_t lock;
    lv_obj_t *scr, *label, *bar, *name;
} sc;

static void scan_progress(int done, int total, const char *name, void *ud)
{
    (void)ud;
    atomic_store(&sc.done, done);
    atomic_store(&sc.total, total);
    pthread_mutex_lock(&sc.lock);
    snprintf(sc.current, sizeof sc.current, "%s", name ? name : "");
    pthread_mutex_unlock(&sc.lock);
}

static void *scan_thread(void *arg)
{
    (void)arg;
    scan_library(sc.music, sc.cache, scan_progress, NULL);
    atomic_store(&sc.finished, 1);
    return NULL;
}

static void scan_poll(lv_timer_t *t)
{
    if (atomic_load(&sc.finished)) {
        lv_timer_del(t);
        pthread_join(sc.thread, NULL);
        lv_obj_t *old = sc.scr;
        show_library(sc.cache);
        lv_obj_del_delayed(old, 500);
        return;
    }
    int total = atomic_load(&sc.total), done = atomic_load(&sc.done);
    if (total > 0) {
        char txt[96];
        snprintf(txt, sizeof txt, tr(S_READING), done, total);
        lv_label_set_text(sc.label, txt);
        lv_bar_set_value(sc.bar, done * 100 / total, LV_ANIM_ON);
        pthread_mutex_lock(&sc.lock);
        const char *dash = strstr(sc.current, " - ");
        lv_label_set_text(sc.name, dash ? dash + 3 : sc.current);
        pthread_mutex_unlock(&sc.lock);
    }
}

void app_create_scanning(const char *music_root, const char *cache_dir)
{
    fonts_init();
    snprintf(sc.music, sizeof sc.music, "%s", music_root);
    snprintf(app_music_root, sizeof app_music_root, "%s", music_root);
    snprintf(sc.cache, sizeof sc.cache, "%s", cache_dir);
    pthread_mutex_init(&sc.lock, NULL);
    char settings[600];
    snprintf(settings, sizeof settings, "%s/settings.txt", cache_dir);
    i18n_init(settings);
    player_init(music_root, settings);
    lock_init();

    sc.scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(sc.scr, lv_color_black(), 0);
    sc.label = lv_label_create(sc.scr);
    lv_label_set_text(sc.label, tr(S_SEARCHING));
    lv_obj_set_style_text_color(sc.label, lv_color_white(), 0);
    lv_obj_set_style_text_font(sc.label, font_body, 0);
    lv_obj_align(sc.label, LV_ALIGN_CENTER, 0, -24);
    sc.bar = lv_bar_create(sc.scr);
    lv_obj_set_size(sc.bar, 200, 6);
    lv_obj_align(sc.bar, LV_ALIGN_CENTER, 0, 4);
    lv_obj_set_style_bg_color(sc.bar, lv_color_hex(0x2a2a30), LV_PART_MAIN);
    lv_obj_set_style_bg_color(sc.bar, lv_color_hex(0xd8d8de), LV_PART_INDICATOR);
    sc.name = lv_label_create(sc.scr);
    lv_label_set_text(sc.name, "");
    lv_obj_set_width(sc.name, 220);
    lv_label_set_long_mode(sc.name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(sc.name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(sc.name, lv_color_hex(0x8a8a94), 0);
    lv_obj_set_style_text_font(sc.name, font_small, 0);
    lv_obj_align(sc.name, LV_ALIGN_CENTER, 0, 30);
    lv_scr_load(sc.scr);

    pthread_create(&sc.thread, NULL, scan_thread, NULL);
    lv_timer_create(scan_poll, 100, NULL);
}

/* ---- gesto "atrás" desde el borde izquierdo y confirmación de salida ---- */

static lv_obj_t *exit_dlg;
static int exit_flag;

int app_exit_requested(void) { return exit_flag; }

static void close_exit_dialog(void) { if (exit_dlg) { lv_obj_del(exit_dlg); exit_dlg = NULL; } }
static void exit_cancel_cb(lv_event_t *e) { close_exit_dialog(); }
static void exit_ok_cb(lv_event_t *e) { close_exit_dialog(); exit_flag = 1; }

static lv_obj_t *dlg_btn(lv_obj_t *parent, const char *txt, int x, int primary, lv_event_cb_t cb)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 104, 42);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, x, -18);
    lv_obj_set_style_radius(b, 21, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? 0xf2f2f6 : 0x34343c), 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(primary ? 0xc8c8ce : 0x4a4a54), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, font_body, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(primary ? 0x111114 : 0xffffff), 0);
    lv_obj_center(l);
    return b;
}

static void show_exit_dialog(void)
{
    if (exit_dlg) return;
    exit_dlg = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(exit_dlg);
    lv_obj_set_size(exit_dlg, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_style_bg_color(exit_dlg, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(exit_dlg, LV_OPA_70, 0);
    lv_obj_add_flag(exit_dlg, LV_OBJ_FLAG_CLICKABLE);              /* bloquea lo de atrás */
    lv_obj_t *box = lv_obj_create(exit_dlg);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 260, 150);
    lv_obj_center(box);
    lv_obj_set_style_radius(box, 24, 0);
    lv_obj_set_style_bg_color(box, lv_color_hex(0x1c1c22), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_t *t = lv_label_create(box);
    lv_label_set_text(t, tr(S_EXIT_TITLE));
    lv_obj_set_style_text_font(t, font_title, 0);
    lv_obj_set_style_text_color(t, lv_color_white(), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);
    player_info pi; player_get(&pi);
    lv_obj_t *sub = lv_label_create(box);
    lv_label_set_text(sub, tr(pi.state == PL_STOPPED ? S_EXIT_STOPPED : S_EXIT_PLAYING));
    lv_obj_set_style_text_font(sub, font_small, 0);
    lv_obj_set_style_text_color(sub, lv_color_hex(0x9a9aa2), 0);
    lv_obj_align(sub, LV_ALIGN_TOP_MID, 0, 52);
    dlg_btn(box, tr(S_CANCEL), -58, 0, exit_cancel_cb);
    dlg_btn(box, tr(S_EXIT), 58, 1, exit_ok_cb);
}

void app_back(void)
{
    if (lock_is_active()) lock_dismiss();
    else if (status_popup_close()) ;
    else if (exit_dlg) close_exit_dialog();
    else if (output_screen_is_open()) output_screen_close();
    else if (filter_screen_is_open()) filter_screen_close();
    else if (nowplaying_is_open()) nowplaying_back();
    else if (tracklist_is_open()) tracklist_back();
    else show_exit_dialog();
}

static void back_async(void *p) { (void)p; app_back(); }

/* Filtro del táctil: un deslizamiento que empieza en el borde izquierdo de la pantalla redonda
 * y avanza hacia la derecha es "atrás". Ese toque no le llega a LVGL (no mueve listas ni carrusel).
 * rot180: el panel del Disc está girado 180° respecto de la interfaz. */
void app_touch_filter(lv_indev_data_t *d, int rot180)
{
    static int was_pressed, tracking, swallow, sx, sy;
    int pressed = d->state == LV_INDEV_STATE_PRESSED;
    int x = d->point.x, y = d->point.y;
    if (rot180) { x = SCREEN_SIZE - 1 - x; y = SCREEN_SIZE - 1 - y; }
    if (pressed && !was_pressed) {
        int dy = y - SCREEN_SIZE / 2;
        float half = sqrtf((float)(SCREEN_SIZE / 2) * (SCREEN_SIZE / 2) - (float)dy * dy);
        float edge = SCREEN_SIZE / 2 - (half > 0 ? half : 0);
        if (x <= edge + 22) { tracking = 1; sx = x; sy = y; }
    }
    if (pressed && tracking) {
        int dx = x - sx, ady = abs(y - sy);
        if (dx > 55 && ady < dx) {                                /* gesto reconocido */
            tracking = 0; swallow = 1;
            printf("gesto atrás desde el borde\n");
            lv_async_call(back_async, NULL);
        }
        if (dx < -10 || ady > 60) tracking = 0;                   /* no era el gesto */
    }
    if (!pressed) { tracking = 0; swallow = 0; }
    if (tracking || swallow) d->state = LV_INDEV_STATE_RELEASED;
    was_pressed = pressed;
}
