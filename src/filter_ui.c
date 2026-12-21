/* Panel "Filtrar": se abre deslizando hacia abajo en el carrusel.
 * Dos pestañas (Artista / Género) con la lista de valores y cuántos álbumes tiene cada uno.
 * Al tocar uno, el carrusel muestra solo esos álbumes; "Todos los álbumes" quita el filtro. */
#include "app.h"
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct { const char *name; int count; } facet;

static lv_obj_t *scr, *prev_scr, *list, *tab_btn[2];
static filter_kind tab = FILTER_ARTIST;
static facet *facets;
static int nfacets;

/* para ordenar: sin "The " / "El " / "La " / "Los " / "Las " al principio */
static const char *sort_name(const char *s)
{
    static const char *art[] = { "the ", "el ", "la ", "los ", "las " };
    for (unsigned i = 0; i < sizeof art / sizeof *art; i++) {
        size_t l = strlen(art[i]);
        if (!strncasecmp(s, art[i], l) && s[l]) return s + l;
    }
    return s;
}

static int cmp_facet(const void *x, const void *y)
{
    const facet *a = x, *b = y;
    int c = strcasecmp(sort_name(a->name), sort_name(b->name));
    return c ? c : strcmp(a->name, b->name);
}

static void collect(filter_kind kind)
{
    free(facets);
    facets = calloc(lib_count() ? lib_count() : 1, sizeof *facets);
    nfacets = 0;
    for (int i = 0; i < lib_count(); i++) {
        const char *v = lib_field(i, kind);
        if (!v) continue;
        int j = 0;
        while (j < nfacets && strcasecmp(facets[j].name, v)) j++;
        if (j == nfacets) facets[nfacets++] = (facet){ v, 0 };
        facets[j].count++;
    }
    qsort(facets, nfacets, sizeof *facets, cmp_facet);
}

static lv_obj_t *label(lv_obj_t *parent, const char *txt, const lv_font_t *f, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    return l;
}

static void apply(filter_kind kind, const char *value)
{
    int cur = coverflow_current();
    lib_set_filter(kind, value);
    coverflow_refilter_keep(cur);
    filter_screen_close();
}

static void all_cb(lv_event_t *e) { (void)e; apply(FILTER_NONE, NULL); }
static void value_cb(lv_event_t *e)
{
    facet *f = lv_event_get_user_data(e);
    apply(tab, f->name);
}

static lv_obj_t *row(const char *title, int count, int selected, lv_event_cb_t cb, void *ud)
{
    lv_obj_t *r = lv_obj_create(list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), 42);
    lv_obj_set_style_radius(r, 12, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x22222a), 0);
    lv_obj_set_style_bg_opa(r, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(r, lv_color_hex(0x2c2c34), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
    lv_obj_t *t = label(r, title, font_list, selected ? 0xf2c14e : 0xececf0);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_size(t, 196, lv_font_get_line_height(font_list));
    lv_obj_align(t, LV_ALIGN_LEFT_MID, 14, 0);
    char n[16]; snprintf(n, sizeof n, "%d", count);
    lv_obj_t *c = label(r, n, font_small, selected ? 0xf2c14e : 0x6a6a74);
    lv_obj_align(c, LV_ALIGN_RIGHT_MID, -14, 0);
    return r;
}

static void style_tabs(void)
{
    for (int i = 0; i < 2; i++) {
        int on = (i == 0) == (tab == FILTER_ARTIST);
        lv_obj_set_style_bg_opa(tab_btn[i], on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(tab_btn[i], 0), lv_color_hex(on ? 0xffffff : 0x8a8a94), 0);
    }
}

static void rebuild(void)
{
    style_tabs();
    lv_obj_clean(list);
    collect(tab);
    filter_kind fk = lib_filter_kind();
    lv_obj_t *sel = row(tr(S_FILTER_ALL), lib_count(), fk == FILTER_NONE, all_cb, NULL);
    for (int i = 0; i < nfacets; i++) {
        int on = fk == tab && !strcasecmp(facets[i].name, lib_filter_value());
        lv_obj_t *r = row(facets[i].name, facets[i].count, on, value_cb, &facets[i]);
        if (on) sel = r;
    }
    lv_obj_update_layout(list);
    lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
    if (sel) lv_obj_scroll_to_view(sel, LV_ANIM_OFF);
}

static void tab_cb(lv_event_t *e)
{
    filter_kind k = (filter_kind)(intptr_t)lv_event_get_user_data(e);
    if (k == tab) return;
    tab = k;
    rebuild();
}

static void gesture_cb(lv_event_t *e)
{
    (void)e;
    if (lv_indev_get_gesture_dir(lv_indev_get_act()) == LV_DIR_TOP) filter_screen_close();
}

static lv_obj_t *tab_button(lv_obj_t *parent, const char *txt, filter_kind k)
{
    lv_obj_t *b = lv_obj_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 100, 30);
    lv_obj_set_style_radius(b, 15, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x2e2e36), 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(b, tab_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    lv_obj_t *l = label(b, txt, font_small, 0xffffff);
    lv_obj_center(l);
    return b;
}

static void create(void)
{
    scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0b0b0e), 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr, gesture_cb, LV_EVENT_GESTURE, NULL);

    lv_obj_t *title = label(scr, tr(S_FILTER_TITLE), font_title, 0xffffff);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 22);

    lv_obj_t *tabs = lv_obj_create(scr);
    lv_obj_remove_style_all(tabs);
    lv_obj_set_size(tabs, 212, 34);
    lv_obj_align(tabs, LV_ALIGN_TOP_MID, 0, 54);
    lv_obj_set_style_radius(tabs, 17, 0);
    lv_obj_set_style_bg_color(tabs, lv_color_hex(0x18181e), 0);
    lv_obj_set_style_bg_opa(tabs, LV_OPA_COVER, 0);
    lv_obj_add_flag(tabs, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_clear_flag(tabs, LV_OBJ_FLAG_SCROLLABLE);
    tab_btn[0] = tab_button(tabs, tr(S_FILTER_ARTIST), FILTER_ARTIST);
    lv_obj_align(tab_btn[0], LV_ALIGN_LEFT_MID, 2, 0);
    tab_btn[1] = tab_button(tabs, tr(S_FILTER_GENRE), FILTER_GENRE);
    lv_obj_align(tab_btn[1], LV_ALIGN_RIGHT_MID, -2, 0);

    list = lv_obj_create(scr);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 270, SCREEN_SIZE - 98);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 98);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 2, 0);
    lv_obj_set_style_pad_bottom(list, 70, 0);       /* la pantalla es redonda: que la última fila suba al centro */
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
}

void filter_screen_open(void)
{
    if (!scr) create();
    if (lv_scr_act() == scr) return;
    prev_scr = lv_scr_act();
    if (lib_filter_kind() != FILTER_NONE) tab = lib_filter_kind();   /* abre en la pestaña del filtro activo */
    rebuild();
    lv_scr_load_anim(scr, LV_SCR_LOAD_ANIM_MOVE_BOTTOM, 220, 0, false);
}

void filter_screen_close(void)
{
    if (!scr || lv_scr_act() != scr) return;
    lv_scr_load_anim(prev_scr ? prev_scr : lv_scr_act(), LV_SCR_LOAD_ANIM_MOVE_TOP, 220, 0, false);
}

int filter_screen_is_open(void) { return scr && lv_scr_act() == scr; }
