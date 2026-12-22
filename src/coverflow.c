/* Carrusel horizontal de portadas.
 * El álbum seleccionado se ve completo en el centro; los vecinos se apilan a izquierda y derecha
 * como discos vistos de canto (franjas verticales cada vez más angostas, bajas y oscuras).
 * La posición es continua (float), así el arrastre, la inercia y el ajuste final son fluidos. */
#include "app.h"
#include "i18n.h"
#include "player.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define SLOTS 12
#define CENTER_Y 146          /* centro vertical de las portadas */
#define PX_PER_ITEM 46.0f     /* cuánto hay que arrastrar para pasar de un álbum al siguiente */
#define SIDE_LIMIT 150        /* distancia máxima al centro (en x) que puede alcanzar una franja */

typedef struct { lv_obj_t *box, *img; int index; } slot_t;

static lv_obj_t *scr, *lbl_album, *lbl_artist, *arc, *np_btn, *top_row, *chip, *chip_lbl;
static slot_t slots[SLOTS];
static float pos, vel, target;
static enum { IDLE, DRAG, FLING, SNAP } state = IDLE;
static float drag_start_pos;
static lv_point_t press_pt, last_pt;
static uint32_t press_ms, last_ms;
static int shown_index = -1;
static int moved;
static int axis;               /* 0 = aún no se sabe, 1 = horizontal (carrusel), 2 = hacia abajo (filtro) */

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

/* Geometría de un elemento a distancia d (negativa = izquierda) del centro:
 * cx = centro horizontal, w = grosor (ancho de la franja), h = alto, dim = oscurecimiento. */
static void geom(float d, float *cx, float *w, float *h, float *dim)
{
    const float S = COVER_SIZE, W1 = 18, H1 = 150, G = 5, STEP = 11.5f;
    float t = fabsf(d), sg = d < 0 ? -1.f : 1.f, off;
    if (t <= 1) {
        float e = t * t * (3 - 2 * t);            /* suavizado */
        *w = S + (W1 - S) * e;
        *h = S + (H1 - S) * e;
        off = (S / 2 + G + W1 / 2) * t;
        *dim = 100 * e;
    } else {
        float k = t - 1;
        *w = fmaxf(W1 - 2.0f * k, 6);
        *h = H1 - 9 * k;
        off = S / 2 + G + W1 / 2 + STEP * k - 0.45f * k * k;
        *dim = fminf(100 + 30 * k, 215);
    }
    /* que la franja quepa en la pantalla redonda */
    float edge = off + *w / 2, maxh = 2 * sqrtf(fmaxf(172 * 172 - edge * edge, 0));
    if (*h > maxh) *h = maxh;
    *cx = SCREEN_SIZE / 2 + sg * off;
}

static void update_labels(int idx)
{
    if (idx == shown_index) return;
    shown_index = idx;
    album_t *a = lib_get(lib_view_index(idx));
    if (!a) return;
    lv_label_set_text(lbl_album, a->album);
    if (a->playlist) lv_label_set_text_fmt(lbl_artist, tr(S_PLAYLIST_N), a->ntracks);
    else lv_label_set_text(lbl_artist, a->artist);
    lv_arc_set_value(arc, lib_view_count() > 1 ? 1000 - idx * 1000 / (lib_view_count() - 1) : 0);
}

static void layout(void)
{
    int n = lib_view_count();
    int base = (int)floorf(pos);
    int center = (int)lroundf(clampf(pos, 0, n - 1));
    lib_keep_view_covers(center, 10);

    /* asignar índices a los slots: de base-6 a base+5 */
    float order[SLOTS];
    for (int s = 0; s < SLOTS; s++) {
        int i = base - 6 + s;
        slot_t *sl = &slots[s];
        sl->index = i;
        float d = i - pos;
        float cx, w, h, dim;
        geom(d, &cx, &w, &h, &dim);
        int visible = i >= 0 && i < n && fabsf(cx - SCREEN_SIZE / 2) + w / 2 <= SIDE_LIMIT && h > 40;
        order[s] = visible ? fabsf(d) : 1e9f;
        if (!visible) { lv_obj_add_flag(sl->box, LV_OBJ_FLAG_HIDDEN); continue; }
        lv_obj_clear_flag(sl->box, LV_OBJ_FLAG_HIDDEN);
        int iw = (int)lroundf(w), ih = (int)lroundf(h);
        lv_obj_set_size(sl->box, iw, ih);
        lv_obj_set_pos(sl->box, (int)lroundf(cx - w / 2), (int)lroundf(CENTER_Y - h / 2));
        /* elegir la versión menos aplastada que, escalada a la altura h, todavía cubra el ancho w */
        float need = w * COVER_SIZE / h;
        int lv = 0;
        for (int l = 3; l >= 0; l--) if (cover_levels[l] >= need - 0.5f) { lv = l; break; }
        const lv_img_dsc_t *c = lib_cover(lib_view_index(i), lv);
        if (c && lv_img_get_src(sl->img) != c) lv_img_set_src(sl->img, c);
        lv_img_set_zoom(sl->img, (uint16_t)lroundf(h * 256.f / COVER_SIZE));
        lv_obj_set_pos(sl->img, (iw - cover_levels[lv]) / 2, (ih - COVER_SIZE) / 2);
        lv_obj_set_style_img_recolor_opa(sl->img, (lv_opa_t)dim, 0);
    }
    /* orden de dibujo: los más lejanos primero, el central encima */
    for (int pass = 0; pass < SLOTS; pass++) {
        int far = -1;
        for (int s = 0; s < SLOTS; s++)
            if (order[s] < 1e8f && (far < 0 || order[s] > order[far])) far = s;
        if (far < 0) break;
        lv_obj_move_foreground(slots[far].box);
        order[far] = 1e9f;
    }
    update_labels(center);
}

static void snap_to(int idx)
{
    target = clampf(idx, 0, lib_view_count() - 1);
    state = SNAP;
}

static void np_clicked(lv_event_t *e) { nowplaying_open(); }

static void update_chip(void)
{
    if (lib_filter_kind() == FILTER_NONE) { lv_obj_add_flag(chip, LV_OBJ_FLAG_HIDDEN); return; }
    lv_label_set_text(chip_lbl, lib_filter_value());
    lv_obj_clear_flag(chip, LV_OBJ_FLAG_HIDDEN);
}

/* El filtro cambió: se queda en el mismo álbum si sigue en la vista; si no, empieza por el primero. */
void coverflow_refilter_keep(int keep_index)
{
    int p = lib_view_find(keep_index);
    pos = target = p >= 0 ? p : 0;
    vel = 0; state = IDLE; shown_index = -1;
    update_chip();
    layout();
}

static void chip_clicked(lv_event_t *e)
{
    int cur = coverflow_current();
    lib_set_filter(FILTER_NONE, NULL);
    coverflow_refilter_keep(cur);
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;
    {   /* botón "reproduciendo" arriba del carrusel */
        player_info pi; player_get(&pi);
        int show = pi.state != PL_STOPPED;
        if (show == lv_obj_has_flag(np_btn, LV_OBJ_FLAG_HIDDEN)) {
            if (show) lv_obj_clear_flag(np_btn, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(np_btn, LV_OBJ_FLAG_HIDDEN);
        }
    }
    static uint32_t prev;
    uint32_t now = lv_tick_get();
    float dt = prev ? (now - prev) / 1000.f : 0.016f;
    prev = now;
    if (dt > 0.05f) dt = 0.05f;
    int n = lib_view_count();
    if (state == FLING) {
        pos += vel * dt;
        vel *= powf(0.04f, dt);                      /* fricción */
        if (pos < -0.4f || pos > n - 0.6f) vel *= 0.5f;
        if (fabsf(vel) < 2.5f) snap_to((int)lroundf(pos + vel * 0.12f));
        layout();
    } else if (state == SNAP) {
        float k = 1 - powf(0.0005f, dt);             /* acercamiento exponencial */
        pos += (target - pos) * k;
        if (fabsf(target - pos) < 0.002f) { pos = target; state = IDLE; }
        layout();
    }
}

static int hit_index(lv_point_t *p)
{
    /* recorrer de adelante hacia atrás (el más cercano al centro primero) */
    int best = -1; float bd = 1e9f;
    for (int s = 0; s < SLOTS; s++) {
        if (lv_obj_has_flag(slots[s].box, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_area_t a; lv_obj_get_coords(slots[s].box, &a);
        if (_lv_area_is_point_on(&a, p, 0)) {
            float d = fabsf(slots[s].index - pos);
            if (d < bd) { bd = d; best = slots[s].index; }
        }
    }
    return best;
}

static void touch_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    lv_indev_t *indev = lv_indev_get_act();
    if (!indev) return;
    lv_point_t p; lv_indev_get_point(indev, &p);
    uint32_t now = lv_tick_get();
    int n = lib_view_count();
    if (code == LV_EVENT_PRESSED) {
        press_pt = last_pt = p; press_ms = last_ms = now;
        drag_start_pos = pos; vel = 0; moved = 0; axis = 0;
        state = DRAG;
    } else if (code == LV_EVENT_PRESSING && state == DRAG) {
        int dx = p.x - press_pt.x, dy = p.y - press_pt.y;
        if (abs(dx) > 8 || abs(dy) > 8) moved = 1;
        if (!axis && (abs(dx) > 10 || abs(dy) > 10)) axis = dy > 0 && dy > abs(dx) ? 2 : 1;
        if (axis == 2) {                             /* deslizar hacia abajo: abrir el filtro */
            if (dy > 45) { snap_to((int)lroundf(pos)); filter_screen_open(); }
            return;
        }
        if (axis != 1) return;
        float np = drag_start_pos - dx / PX_PER_ITEM;
        if (np < 0) np *= 0.35f;                     /* rebote en los extremos */
        if (np > n - 1) np = (n - 1) + (np - (n - 1)) * 0.35f;
        if (now > last_ms) {
            float inst = -(p.x - last_pt.x) / PX_PER_ITEM / ((now - last_ms) / 1000.f);
            vel = vel * 0.6f + inst * 0.4f;
            last_pt = p; last_ms = now;
        }
        pos = np;
        layout();
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        if (state != DRAG) return;
        if (!moved && now - press_ms < 400) {
            int idx = hit_index(&press_pt);
            if (idx >= 0 && idx == (int)lroundf(pos) && fabsf(idx - pos) < 0.3f) {
                state = IDLE; pos = idx; layout();
                tracklist_open(lib_view_index(idx));
            } else if (idx >= 0) {
                snap_to(idx);
            } else snap_to((int)lroundf(pos));
            return;
        }
        if (now - last_ms > 80) vel = 0;             /* se detuvo antes de soltar */
        vel = clampf(vel, -40, 40);
        if (fabsf(vel) > 2.5f) state = FLING;
        else snap_to((int)lroundf(pos));
    }
}

void coverflow_create(void)
{
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, touch_cb, LV_EVENT_ALL, NULL);

    for (int s = 0; s < SLOTS; s++) {
        lv_obj_t *box = lv_obj_create(scr);
        lv_obj_remove_style_all(box);
        lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(box, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *img = lv_img_create(box);
        lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
        lv_img_set_antialias(img, true);
        lv_obj_set_style_img_recolor(img, lv_color_black(), 0);
        slots[s].box = box; slots[s].img = img; slots[s].index = -1;
    }

    lbl_album = lv_label_create(scr);
    lv_obj_set_width(lbl_album, 260);
    lv_label_set_long_mode(lbl_album, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(lbl_album, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(lbl_album, lv_color_white(), 0);
    lv_obj_set_style_text_font(lbl_album, font_title, 0);
    lv_obj_align(lbl_album, LV_ALIGN_TOP_MID, 0, 254);

    lbl_artist = lv_label_create(scr);
    lv_obj_set_width(lbl_artist, 230);
    lv_label_set_long_mode(lbl_artist, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(lbl_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(lbl_artist, lv_color_hex(0x9a9aa2), 0);
    lv_obj_set_style_text_font(lbl_artist, font_body, 0);
    lv_obj_align(lbl_artist, LV_ALIGN_TOP_MID, 0, 281);

    /* indicador de posición sobre el borde inferior de la pantalla redonda (izquierda = A) */
    arc = lv_arc_create(scr);
    lv_obj_set_size(arc, 348, 348);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, 55, 125);
    lv_arc_set_range(arc, 0, 1000);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(arc, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(arc, lv_color_hex(0x2a2a30), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(arc, lv_color_hex(0xd8d8de), LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc, 1, LV_PART_KNOB);

    status_create(scr);

    /* fila superior: botón "reproduciendo" y la pastilla del filtro activo (tocarla quita el filtro) */
    top_row = lv_obj_create(scr);
    lv_obj_remove_style_all(top_row);
    lv_obj_set_size(top_row, 260, 34);
    lv_obj_align(top_row, LV_ALIGN_TOP_MID, 0, 26);   /* debajo de la línea de batería y brillo */
    lv_obj_set_flex_flow(top_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top_row, 8, 0);
    lv_obj_clear_flag(top_row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    np_btn = lv_obj_create(top_row);
    lv_obj_remove_style_all(np_btn);
    lv_obj_set_size(np_btn, 34, 34);
    lv_obj_set_style_radius(np_btn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(np_btn, lv_color_hex(0x2a2a32), 0);
    lv_obj_set_style_bg_opa(np_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(np_btn, lv_color_hex(0x44444e), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(np_btn, 10);
    lv_obj_add_flag(np_btn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(np_btn, np_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ic = lv_label_create(np_btn);
    lv_label_set_text(ic, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(ic, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(0xf2c14e), 0);
    lv_obj_center(ic);

    chip = lv_obj_create(top_row);
    lv_obj_remove_style_all(chip);
    lv_obj_set_size(chip, LV_SIZE_CONTENT, 30);
    lv_obj_set_style_radius(chip, 15, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(0x2a2a32), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(chip, lv_color_hex(0x44444e), LV_STATE_PRESSED);
    lv_obj_set_style_pad_hor(chip, 12, 0);
    lv_obj_set_style_pad_column(chip, 8, 0);
    lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_ext_click_area(chip, 8);
    lv_obj_add_flag(chip, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(chip, chip_clicked, LV_EVENT_CLICKED, NULL);
    chip_lbl = lv_label_create(chip);
    lv_label_set_long_mode(chip_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_style_max_width(chip_lbl, 150, 0);
    lv_obj_set_style_text_font(chip_lbl, font_small, 0);
    lv_obj_set_style_text_color(chip_lbl, lv_color_hex(0xf2c14e), 0);
    lv_obj_t *x = lv_label_create(chip);
    lv_label_set_text(x, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_font(x, &lv_font_montserrat_12, 0);
    lv_obj_set_style_text_color(x, lv_color_hex(0x9a9aa2), 0);

    lv_timer_create(tick_cb, 16, NULL);
    layout();
}

int coverflow_current(void)
{
    if (!lib_view_count()) return -1;
    return lib_view_index(state == SNAP ? (int)target : (int)lroundf(clampf(pos, 0, lib_view_count() - 1)));
}

void coverflow_show(void)
{
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 220, 0, false);
}

void coverflow_step(int delta)
{
    int cur = state == SNAP ? (int)target : (int)lroundf(pos);
    snap_to(cur + delta);
}

void coverflow_activate(void)
{
    if (state == DRAG) return;
    int idx = state == SNAP ? (int)target : (int)lroundf(clampf(pos, 0, lib_view_count() - 1));
    pos = idx; state = IDLE;
    layout();
    tracklist_open(lib_view_index(idx));
}
