/* Lista de canciones de un álbum (solo títulos, sin el artista). */
#include "app.h"
#include "i18n.h"
#include "player.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static lv_obj_t *scr;
static int open_index = -1;
static lv_obj_t **row_titles;      /* etiquetas de título, para resaltar la que suena */
static int nrows, hl_row = -1;
static lv_timer_t *hl_timer;

#define COLOR_TITLE 0xececf0
#define COLOR_PLAYING 0xf2c14e

static void highlight_playing(lv_timer_t *t)
{
    (void)t;
    if (!scr) return;
    player_info pi; player_get(&pi);
    int row = (pi.state != PL_STOPPED && pi.album == open_index) ? pi.track : -1;
    if (row == hl_row) return;
    if (hl_row >= 0 && hl_row < nrows) lv_obj_set_style_text_color(row_titles[hl_row], lv_color_hex(COLOR_TITLE), 0);
    if (row >= 0 && row < nrows) lv_obj_set_style_text_color(row_titles[row], lv_color_hex(COLOR_PLAYING), 0);
    hl_row = row;
}

static void track_clicked(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    player_info pi; player_get(&pi);
    /* tocar la canción que ya suena solo abre la pantalla de reproducción */
    if (!(pi.state != PL_STOPPED && pi.album == open_index && pi.track == i)) player_play_album(open_index, i);
    highlight_playing(NULL);
    nowplaying_open();
}

/* "Reproducción aleatoria": activa el shuffle y empieza por una canción al azar */
static void shuffle_clicked(lv_event_t *e)
{
    (void)e;
    player_set_shuffle(1);
    player_play_album(open_index, PLAYER_FROM_START);
    highlight_playing(NULL);
    nowplaying_open();
}

/* al empezar a desplazar la lista, quitar el resaltado de la fila tocada */
static void unpress_rows(lv_event_t *e)
{
    lv_obj_t *list = lv_event_get_target(e);
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(list); i++)
        lv_obj_clear_state(lv_obj_get_child(list, i), LV_STATE_PRESSED);
}

static void back_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_GESTURE) {
        if (lv_indev_get_gesture_dir(lv_indev_get_act()) != LV_DIR_RIGHT) return;
    }
    tracklist_back();
}

static lv_obj_t *add_label(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

void tracklist_open(int idx)
{
    album_t *a = lib_get(idx);
    if (!a) return;
    int n; const track_t *t = lib_tracks(idx, &n);
    lv_obj_t *old = scr;
    open_index = idx;

    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0b0b0e), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, back_cb, LV_EVENT_GESTURE, NULL);

    /* encabezado: tocarlo vuelve al carrusel */
    lv_obj_t *hdr = lv_obj_create(scr);
    lv_obj_remove_style_all(hdr);
    lv_obj_set_size(hdr, 230, 52);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 14);
    lv_obj_add_flag(hdr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(hdr, back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ta = add_label(hdr, a->album, font_title, 0xffffff);
    lv_obj_set_width(ta, 200);
    lv_label_set_long_mode(ta, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(ta, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(ta, LV_ALIGN_TOP_MID, 0, 6);
    char sub[200];
    if (a->playlist) { char pl[64]; snprintf(pl, sizeof pl, tr(S_PLAYLIST_N), n); snprintf(sub, sizeof sub, "‹  %s", pl); }
    else snprintf(sub, sizeof sub, "‹  %s%s%s", a->artist, a->year[0] ? " · " : "", a->year);
    lv_obj_t *tb = add_label(hdr, sub, font_small, 0x8a8a94);
    lv_obj_set_width(tb, 220);
    lv_label_set_long_mode(tb, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(tb, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(tb, LV_ALIGN_TOP_MID, 0, 32);

    /* lista */
    lv_obj_t *list = lv_obj_create(scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 284, 282);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 72);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_bottom(list, 90, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(list, unpress_rows, LV_EVENT_SCROLL_BEGIN, NULL);

    free(row_titles);
    row_titles = calloc(n ? n : 1, sizeof *row_titles);
    nrows = n; hl_row = -1;
    if (n > 1) {                                       /* primera fila: reproducción aleatoria */
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), 42);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x26262e), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, shuffle_clicked, LV_EVENT_CLICKED, NULL);
        lv_obj_t *ic = add_label(row, LV_SYMBOL_SHUFFLE, &lv_font_montserrat_14, COLOR_PLAYING);
        lv_obj_set_width(ic, 26);
        lv_obj_set_style_text_align(ic, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(ic, LV_ALIGN_LEFT_MID, 2, 0);
        lv_obj_t *lt = add_label(row, tr(S_SHUFFLE_PLAY), font_list, COLOR_PLAYING);
        lv_obj_align(lt, LV_ALIGN_LEFT_MID, 38, 0);
    }
    int multi = n > 0 && t[n - 1].disc > 1, last_disc = 0;
    for (int i = 0; i < n; i++) {
        if (multi && t[i].disc != last_disc) {
            last_disc = t[i].disc;
            char d[32]; snprintf(d, sizeof d, tr(S_DISC_N), last_disc);
            lv_obj_t *dl = add_label(list, d, font_small, 0x6a6a74);
            lv_obj_set_style_pad_top(dl, i ? 12 : 2, 0);
            lv_obj_set_style_pad_bottom(dl, 4, 0);
            lv_obj_set_style_pad_left(dl, 8, 0);
        }
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        lv_obj_set_size(row, LV_PCT(100), a->playlist ? 52 : 42);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(row, LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_set_style_radius(row, 10, 0);
        lv_obj_set_style_bg_color(row, lv_color_hex(0x26262e), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(row, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_event_cb(row, track_clicked, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        char num[8]; snprintf(num, sizeof num, "%d", t[i].track);
        lv_obj_t *ln = add_label(row, num, font_small, 0x6a6a74);
        lv_obj_set_width(ln, 26);
        lv_obj_set_style_text_align(ln, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(ln, LV_ALIGN_LEFT_MID, 2, 0);
        lv_obj_t *lt = add_label(row, t[i].title, font_list, COLOR_TITLE);
        row_titles[i] = lt;
        lv_label_set_long_mode(lt, LV_LABEL_LONG_DOT);
        lv_obj_set_size(lt, 196, lv_font_get_line_height(font_list));
        if (a->playlist && t[i].artist[0]) {           /* playlist: el artista debajo del título */
            lv_obj_align(lt, LV_ALIGN_LEFT_MID, 38, -9);
            lv_obj_t *la = add_label(row, t[i].artist, font_small, 0x8a8a94);
            lv_label_set_long_mode(la, LV_LABEL_LONG_DOT);
            lv_obj_set_size(la, 196, lv_font_get_line_height(font_small));
            lv_obj_align(la, LV_ALIGN_LEFT_MID, 38, 11);
            lv_obj_add_flag(la, LV_OBJ_FLAG_GESTURE_BUBBLE);
        } else lv_obj_align(lt, LV_ALIGN_LEFT_MID, 38, 0);
        lv_obj_t *ld = add_label(row, t[i].duration, font_small, 0x6a6a74);
        lv_obj_align(ld, LV_ALIGN_RIGHT_MID, -6, 0);
    }

    highlight_playing(NULL);
    if (!hl_timer) hl_timer = lv_timer_create(highlight_playing, 500, NULL);
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_MOVE_LEFT, 220, 0, false);
    if (old) { nowplaying_forget_screen(old); lv_obj_del_delayed(old, 400); }
}

void tracklist_back(void)
{
    if (!scr) return;
    lv_obj_t *old = scr;
    scr = NULL;
    open_index = -1;
    nrows = 0; hl_row = -1;
    coverflow_show();
    nowplaying_forget_screen(old);
    lv_obj_del_delayed(old, 400);
}

int tracklist_is_open(void) { return scr != NULL && lv_scr_act() == scr; }
