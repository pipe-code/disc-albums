/* Pantalla "Salida de audio": audífonos con cable o un dispositivo Bluetooth.
 * Al abrirla se enciende el Bluetooth y se buscan dispositivos; solo se conecta al que el usuario toca.
 * Si se cierra sin conexión, el Bluetooth se apaga. */
#include "app.h"
#include "bt.h"
#include "i18n.h"
#include "player.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *scr, *prev_scr, *list, *status_lbl, *rescan_btn;
static lv_timer_t *timer;
static unsigned shown_version = ~0u;
static int shown_bt = -1;

static lv_obj_t *label(lv_obj_t *parent, const char *txt, const lv_font_t *f, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static void wired_cb(lv_event_t *e)
{
    bt_stop();                                   /* desconecta y apaga el Bluetooth; el audio vuelve al cable */
    shown_version = ~0u;
}

static void device_cb(lv_event_t *e)
{
    const char *addr = lv_event_get_user_data(e);
    bt_status st; bt_get(&st);
    if (strcmp(st.link, addr) != 0) bt_connect(addr);   /* solo cuando el usuario lo toca */
}

static void rescan_cb(lv_event_t *e) { bt_scan(); }

static lv_obj_t *row(const char *title, const char *sub, int selected, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = lv_obj_create(list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), sub && sub[0] ? 52 : 44);
    lv_obj_set_style_radius(r, 12, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(selected ? 0x2c2c34 : 0x26262e), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x22222a), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *t = label(r, title, font_list, selected ? 0xf2c14e : 0xececf0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_size(t, 200, lv_font_get_line_height(font_list));
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 14, sub && sub[0] ? -9 : 0);
    if (sub && sub[0]) {
        lv_obj_t *s = label(r, sub, font_small, 0x8a8a94);
        lv_obj_align(s, LV_ALIGN_LEFT_MID, 14, 11);
    }
    if (selected) {
        lv_obj_t *c = label(r, LV_SYMBOL_OK, &lv_font_montserrat_14, 0xf2c14e);
        lv_obj_align(c, LV_ALIGN_RIGHT_MID, -14, 0);
    }
    return r;
}

static void rebuild(void)
{
    bt_status st; bt_get(&st);
    int is_bt = player_output_is_bt();
    if (st.version == shown_version && is_bt == shown_bt) return;
    shown_version = st.version; shown_bt = is_bt;

    lv_obj_clean(list);
    row(tr(S_OUT_WIRED), NULL, !is_bt, wired_cb, NULL);
    lv_obj_t *sec = label(list, "BLUETOOTH", font_small, 0x6a6a74);
    lv_obj_set_style_pad_top(sec, 10, 0);
    lv_obj_set_style_pad_left(sec, 14, 0);
    static char addrs[BT_MAX_DEVS][18];
    for (int i = 0; i < st.ndevs; i++) {
        bt_dev *d = &st.devs[i];
        int linked = !strcmp(st.link, d->addr);
        snprintf(addrs[i], sizeof addrs[i], "%s", d->addr);
        row(d->name, linked ? tr(S_BT_CONNECTED) : d->paired ? tr(S_BT_PAIRED) : "", linked && is_bt, device_cb, addrs[i]);
    }

    const char *msg = "";
    switch (st.state) {
    case BT_OFF:        msg = ""; break;
    case BT_STARTING:   msg = tr(S_BT_STARTING); break;
    case BT_SCANNING:   msg = tr(S_BT_SEARCHING); break;
    case BT_PAIRING:    msg = tr(S_BT_PAIRING); break;
    case BT_CONNECTING: msg = tr(S_BT_CONNECTING); break;
    case BT_FAILED:     msg = tr(S_BT_UNAVAILABLE); break;
    case BT_IDLE:
        if (!strcmp(st.error, "pair")) msg = tr(S_BT_ERR_PAIR);
        else if (!strcmp(st.error, "connect")) msg = tr(S_BT_ERR_CONNECT);
        else if (st.ndevs == 0) msg = tr(S_BT_NONE);
        else if (!st.link[0]) msg = tr(S_BT_TAP);
        break;
    }
    lv_label_set_text(status_lbl, msg);
    if (st.state == BT_IDLE) lv_obj_clear_flag(rescan_btn, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(rescan_btn, LV_OBJ_FLAG_HIDDEN);
}

static void tick(lv_timer_t *t) { (void)t; if (lv_scr_act() == scr) rebuild(); }

void output_screen_close(void)
{
    if (!scr || lv_scr_act() != scr) return;
    bt_status st; bt_get(&st);
    if (!st.link[0] && st.state != BT_PAIRING && st.state != BT_CONNECTING) bt_stop();   /* sin conexión: apagar */
    lv_scr_load_anim(prev_scr ? prev_scr : lv_scr_act(), LV_SCR_LOAD_ANIM_MOVE_RIGHT, 200, 0, false);
}

static void gesture_cb(lv_event_t *e)
{
    lv_dir_t d = lv_indev_get_gesture_dir(lv_indev_get_act());
    if (d == LV_DIR_RIGHT || d == LV_DIR_BOTTOM) output_screen_close();
}

static void create(void)
{
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0b0b0e), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);

    lv_obj_t *title = label(scr, tr(S_OUT_TITLE), font_title, 0xffffff);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 26);
    status_lbl = label(scr, "", font_small, 0x9a9aa2);
    lv_obj_set_width(status_lbl, 240);
    lv_label_set_long_mode(status_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(status_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(status_lbl, LV_ALIGN_TOP_MID, 0, 54);

    list = lv_obj_create(scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 270, 214);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 88);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_style_pad_bottom(list, 40, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);

    rescan_btn = lv_obj_create(scr);
    lv_obj_remove_style_all(rescan_btn);
    lv_obj_set_size(rescan_btn, 150, 34);
    lv_obj_align(rescan_btn, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_set_style_radius(rescan_btn, 17, 0);
    lv_obj_set_style_bg_color(rescan_btn, lv_color_hex(0x2a2a32), 0);
    lv_obj_set_style_bg_opa(rescan_btn, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(rescan_btn, lv_color_hex(0x44444e), LV_STATE_PRESSED);
    lv_obj_add_flag(rescan_btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(rescan_btn, rescan_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *rl = label(rescan_btn, tr(S_BT_RESCAN), font_small, 0xffffff);
    lv_obj_center(rl);

    timer = lv_timer_create(tick, 300, NULL);
}

void output_screen_open(void)
{
    if (!scr) create();
    if (lv_scr_act() == scr) return;
    prev_scr = lv_scr_act();
    shown_version = ~0u;
    bt_start();                                  /* enciende el Bluetooth y busca */
    rebuild();
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
}

int output_screen_is_open(void) { return scr && lv_scr_act() == scr; }
