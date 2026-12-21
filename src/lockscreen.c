/* Pantalla de bloqueo, como la del reproductor original:
 * al apagar la pantalla con el botón de encendido se prepara; al encenderla se ve el GIF elegido
 * en "Pantalla de bloqueo personalizada" y deslizando el dedo se vuelve a la app. */
#include "app.h"
#include "i18n.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static lv_obj_t *lock, *gif, *hint;
static int locked;
static lv_point_t press_pt;
static char gif_path[1024];

static int exists(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISREG(st.st_mode); }

static int is_image(const char *n)
{
    size_t l = strlen(n);
    return l > 4 && (!strcasecmp(n + l - 4, ".gif") || !strcasecmp(n + l - 4, ".png") || !strcasecmp(n + l - 4, ".jpg"));
}

/* raíz de la tarjeta: la carpeta de música sin el "/Music" final */
static void tf_root(char *out, size_t n)
{
    snprintf(out, n, "%s", app_music_root);
    size_t l = strlen(out);
    if (l >= 6 && !strcmp(out + l - 6, "/Music")) out[l - 6] = 0;
}

/* Diagnóstico (solo lectura): dónde guarda el Disc el GIF elegido. Se registra una vez en log.txt. */
static void log_lock_config(void)
{
    static int done;
    if (done) return;
    done = 1;
    FILE *q = popen(
        "for d in /usr/data/fiio/db/*.db; do echo \"== $d: $(sqlite3 -readonly \"$d\" .tables 2>&1 | tr -s ' \\n' ' ')\"; done; "
        "for d in /usr/data/fiio/db/*.db; do sqlite3 -readonly \"$d\" .dump 2>/dev/null | grep -i -E 'customcover|[.]gif' | head -5; done; "
        "grep -rIl -i -E 'customcover|[.]gif' /usr/data/fiio /usr/project/config 2>/dev/null | head -10; "
        "find /usr/data -maxdepth 4 -iname '*.gif' 2>/dev/null | head -10", "r");
    if (!q) return;
    char line[512];
    printf("config de pantalla de bloqueo:\n");
    while (fgets(line, sizeof line, q)) printf("  %s", line);
    pclose(q);
}

static void find_lock_image(void)
{
    char root[512], dir[600];
    log_lock_config();
    tf_root(root, sizeof root);
    snprintf(dir, sizeof dir, "%s/CustomCover", root);
    gif_path[0] = 0;
    /* 1) la imagen que el usuario eligió en el reproductor original (solo lectura) */
    FILE *q = popen("sqlite3 -readonly /usr/data/fiio/db/sysconfig.db 'SELECT * FROM SYSCONFIG LIMIT 1' 2>/dev/null", "r");
    if (q) {
        char row[4096] = "";
        if (!fgets(row, sizeof row, q)) row[0] = 0;
        pclose(q);
        row[strcspn(row, "\r\n")] = 0;
        for (char *tok = strtok(row, "|"); tok && !gif_path[0]; tok = strtok(NULL, "|")) {
            if (!is_image(tok)) continue;
            const char *base = strrchr(tok, '/');
            base = base ? base + 1 : tok;
            char cand[1024];
            if (tok[0] == '/' && exists(tok)) snprintf(gif_path, sizeof gif_path, "%s", tok);
            else { snprintf(cand, sizeof cand, "%s/%s", dir, base); if (exists(cand)) snprintf(gif_path, sizeof gif_path, "%s", cand); }
        }
    }
    /* 2) el nombre de un GIF de CustomCover mencionado en cualquier base de datos del Disc (solo lectura) */
    if (!gif_path[0]) {
        FILE *q = popen("for d in /usr/data/fiio/db/*.db; do sqlite3 -readonly \"$d\" .dump 2>/dev/null; done"
                        " | grep -o -i -E \"[^'\\\"/|,()]+[.](gif|png|jpg)\" | head -20", "r");
        char name[256];
        while (q && !gif_path[0] && fgets(name, sizeof name, q)) {
            name[strcspn(name, "\r\n")] = 0;
            char *b = name; while (*b == ' ') b++;
            char cand[1024];
            snprintf(cand, sizeof cand, "%s/%s", dir, b);
            if (exists(cand)) { snprintf(gif_path, sizeof gif_path, "%s", cand); printf("bloqueo: elegido en la base de datos (%s)\n", b); }
        }
        if (q) pclose(q);
    }
    /* 3) una copia del GIF activo en la memoria interna del Disc (la más reciente) */
    if (!gif_path[0]) {
        FILE *q = popen("f=$(find /usr/data -maxdepth 5 -iname '*.gif' 2>/dev/null); [ -n \"$f\" ] && ls -t $f 2>/dev/null | head -1", "r");
        char p[1024] = "";
        if (q) { if (!fgets(p, sizeof p, q)) p[0] = 0; pclose(q); }
        p[strcspn(p, "\r\n")] = 0;
        if (p[0] && exists(p)) { snprintf(gif_path, sizeof gif_path, "%s", p); printf("bloqueo: copia interna del Disc\n"); }
    }
    /* 4) si no, la primera imagen de CustomCover */
    if (!gif_path[0]) {
        DIR *d = opendir(dir);
        struct dirent *e;
        char best[256] = "";
        while (d && (e = readdir(d)))
            if (e->d_name[0] != '.' && is_image(e->d_name) && (!best[0] || strcmp(e->d_name, best) < 0))
                snprintf(best, sizeof best, "%s", e->d_name);
        if (d) closedir(d);
        if (best[0]) snprintf(gif_path, sizeof gif_path, "%s/%s", dir, best);
    }
    printf("pantalla de bloqueo: %s\n", gif_path[0] ? gif_path : "(sin imagen)");
}

static void unlock_done(lv_anim_t *a) { (void)a; if (lock) lv_obj_add_flag(lock, LV_OBJ_FLAG_HIDDEN); }
static void set_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }

void lock_dismiss(void)
{
    if (!locked) return;
    locked = 0;
    if (gif) { lv_obj_del(gif); gif = NULL; }                 /* deja de decodificar el GIF */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, lock);
    lv_anim_set_values(&a, LV_OPA_COVER, LV_OPA_TRANSP);
    lv_anim_set_time(&a, 220);
    lv_anim_set_exec_cb(&a, set_opa);
    lv_anim_set_ready_cb(&a, unlock_done);
    lv_anim_start(&a);
}

static void lock_cb(lv_event_t *e)
{
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_get_act();
    if (!in) return;
    lv_point_t p; lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) press_pt = p;
    else if (c == LV_EVENT_RELEASED) {
        int dx = p.x - press_pt.x, dy = p.y - press_pt.y;
        if (dx * dx + dy * dy > 60 * 60) lock_dismiss();      /* deslizar en cualquier dirección */
    }
}

/* Se llama al apagar la pantalla: deja lista la pantalla de bloqueo para cuando se encienda. */
void lock_activate(void)
{
    char before[sizeof gif_path];
    snprintf(before, sizeof before, "%s", gif_path);
    find_lock_image();                                      /* cada vez: el usuario puede haberlo cambiado */
    if (gif && strcmp(before, gif_path)) { lv_obj_del(gif); gif = NULL; }
    if (!lock) {
        lock = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(lock);
        lv_obj_set_size(lock, SCREEN_SIZE, SCREEN_SIZE);
        lv_obj_set_style_bg_color(lock, lv_color_black(), 0);
        lv_obj_set_style_bg_opa(lock, LV_OPA_COVER, 0);
        lv_obj_add_flag(lock, LV_OBJ_FLAG_CLICKABLE);          /* lo de atrás no recibe toques */
        lv_obj_clear_flag(lock, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(lock, lock_cb, LV_EVENT_ALL, NULL);
        hint = lv_label_create(lock);
        lv_label_set_text(hint, tr(S_SWIPE_BACK));
        lv_obj_set_style_text_font(hint, font_small, 0);
        lv_obj_set_style_text_color(hint, lv_color_white(), 0);
        lv_obj_set_style_text_opa(hint, LV_OPA_70, 0);
        lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -26);
    }
    lv_anim_del(lock, set_opa);
    lv_obj_set_style_opa(lock, LV_OPA_COVER, 0);
    lv_obj_clear_flag(lock, LV_OBJ_FLAG_HIDDEN);
    if (!gif && gif_path[0]) {
        char src[1040];
        snprintf(src, sizeof src, "%c:%s", LV_FS_STDIO_LETTER, gif_path);   /* LVGL lee el archivo por su sistema stdio */
        size_t l = strlen(gif_path);
        if (!strcasecmp(gif_path + l - 4, ".gif")) { gif = lv_gif_create(lock); lv_gif_set_src(gif, src); }
        else { gif = lv_img_create(lock); lv_img_set_src(gif, src); }
        lv_obj_center(gif);
        lv_obj_clear_flag(gif, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_move_background(gif);
    }
    locked = 1;
}

int lock_is_active(void) { return locked; }
