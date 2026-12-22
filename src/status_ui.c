/* Línea de estado arriba del carrusel: batería (con su porcentaje) y un sol para el brillo.
 * La app tapa la cortina nativa del Disc, así que esta es la forma de ver la batería y cambiar el brillo.
 * Tocar el sol abre una ventanita con un deslizador; tocar fuera la cierra. */
#include "app.h"
#include "hw.h"
#include <math.h>
#include <stdio.h>

static lv_obj_t *bat_lbl, *popup, *pct_lbl;

static lv_obj_t *sun(lv_obj_t *parent, int size, uint32_t color)
{
    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, size, size);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    /* misma paridad que la caja: así el centro cae justo en el medio (con impares quedaba medio píxel corrido) */
    int core = (size / 2) & ~1, dot = 2;
    if (size & 1) core |= 1, dot = 3;
    lv_obj_t *c = lv_obj_create(box);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, core, core);
    lv_obj_set_style_radius(c, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_center(c);
    static const int8_t dir[8][2] = { {0,-10}, {7,-7}, {10,0}, {7,7}, {0,10}, {-7,7}, {-10,0}, {-7,-7} };
    float r = (size - dot) / 2.0f / 10.0f;
    for (int i = 0; i < 8; i++) {                       /* rayos: 8 puntos alrededor */
        lv_obj_t *d = lv_obj_create(box);
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, dot, dot);
        lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(d, lv_color_hex(color), 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_align(d, LV_ALIGN_CENTER, (lv_coord_t)lroundf(dir[i][0] * r), (lv_coord_t)lroundf(dir[i][1] * r));
    }
    return box;
}

static void update_battery(lv_timer_t *t)
{
    (void)t;
    int p, ch;
    if (!bat_lbl) return;
    if (hw_battery(&p, &ch) != 0) { lv_label_set_text(bat_lbl, LV_SYMBOL_BATTERY_EMPTY " --"); return; }
    const char *ic = p > 85 ? LV_SYMBOL_BATTERY_FULL : p > 60 ? LV_SYMBOL_BATTERY_3 : p > 35 ? LV_SYMBOL_BATTERY_2
                   : p > 12 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
    lv_label_set_text_fmt(bat_lbl, "%s%s %d%%", ch ? LV_SYMBOL_CHARGE " " : "", ic, p);
    lv_obj_set_style_text_color(bat_lbl, lv_color_hex(ch ? 0x7ed491 : p <= 15 ? 0xff6b5e : 0xc8c8d0), 0);
}

static void close_popup(lv_event_t *e)
{
    (void)e;
    if (popup) { lv_obj_del_async(popup); popup = NULL; }
}

static void slider_cb(lv_event_t *e)
{
    int v = lv_slider_get_value(lv_event_get_target(e));
    hw_brightness_set(v);
    lv_label_set_text_fmt(pct_lbl, "%d%%", v);
}

static void open_popup(lv_event_t *e)
{
    (void)e;
    if (popup) return;
    popup = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(popup);
    lv_obj_set_size(popup, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_style_bg_color(popup, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(popup, LV_OPA_60, 0);
    lv_obj_add_flag(popup, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(popup, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(popup, close_popup, LV_EVENT_CLICKED, NULL);

    lv_obj_t *panel = lv_obj_create(popup);
    lv_obj_remove_style_all(panel);
    lv_obj_set_size(panel, 260, 112);
    lv_obj_center(panel);
    lv_obj_set_style_radius(panel, 28, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x1c1c22), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_add_flag(panel, LV_OBJ_FLAG_CLICKABLE);              /* tocar el panel no lo cierra */
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *s = sun(panel, 22, 0xf2c14e);
    lv_obj_align(s, LV_ALIGN_TOP_LEFT, 22, 20);
    pct_lbl = lv_label_create(panel);
    lv_obj_set_style_text_font(pct_lbl, font_body, 0);
    lv_obj_set_style_text_color(pct_lbl, lv_color_white(), 0);
    lv_obj_align(pct_lbl, LV_ALIGN_TOP_RIGHT, -24, 18);

    lv_obj_t *sl = lv_slider_create(panel);
    lv_obj_set_size(sl, 200, 8);
    lv_obj_align(sl, LV_ALIGN_BOTTOM_MID, 0, -30);
    lv_slider_set_range(sl, 5, 100);
    int b = hw_brightness_get();
    lv_slider_set_value(sl, b < 5 ? 60 : b, LV_ANIM_OFF);
    lv_label_set_text_fmt(pct_lbl, "%d%%", (int)lv_slider_get_value(sl));
    lv_obj_set_ext_click_area(sl, 18);
    lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_20, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0xf2c14e), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_white(), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 6, LV_PART_KNOB);
    lv_obj_clear_flag(sl, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(sl, slider_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

int status_popup_close(void)
{
    if (!popup) return 0;
    close_popup(NULL);
    return 1;
}

void status_create(lv_obj_t *parent)
{
    lv_obj_t *row = lv_obj_create(parent);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, 18);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 14, 0);
    lv_obj_clear_flag(row, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

    bat_lbl = lv_label_create(row);
    lv_obj_set_style_text_font(bat_lbl, &lv_font_montserrat_12, 0);
    lv_label_set_text(bat_lbl, "");

    lv_obj_t *btn = lv_obj_create(row);                     /* el sol: abre el brillo */
    lv_obj_remove_style_all(btn);
    lv_obj_set_size(btn, 18, 18);
    lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(btn, 14);
    lv_obj_add_event_cb(btn, open_popup, LV_EVENT_CLICKED, NULL);
    lv_obj_t *s = sun(btn, 14, 0xc8c8d0);
    lv_obj_center(s);

    update_battery(NULL);
    lv_timer_create(update_battery, 30000, NULL);
}
