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

/* El Disc copia el GIF elegido en "Pantalla de bloqueo personalizada" a esta ruta (tabla CUSTOM_THEME). */
#define DISC_LOCK_GIF "/usr/data/fiio/custom_gif.gif"

/* Se busca una sola vez, al abrir la app: mientras la app está abierta no se puede cambiar el GIF. */
static void find_lock_image(void)
{
    char root[512], dir[600];
    gif_path[0] = 0;
    if (exists(DISC_LOCK_GIF)) snprintf(gif_path, sizeof gif_path, "%s", DISC_LOCK_GIF);
    else {                                                  /* respaldo: la primera imagen de CustomCover */
        tf_root(root, sizeof root);
        snprintf(dir, sizeof dir, "%s/CustomCover", root);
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

/* pausa o reanuda la animación del GIF (oculto o con la pantalla apagada no hace falta decodificarlo) */
static void gif_run(int on)
{
    if (!gif || !gif_path[0]) return;
    size_t l = strlen(gif_path);
    if (strcasecmp(gif_path + l - 4, ".gif")) return;
    lv_timer_t *t = ((lv_gif_t *)gif)->timer;
    if (on) lv_timer_resume(t); else lv_timer_pause(t);
}

static void unlock_done(lv_anim_t *a) { (void)a; if (lock) lv_obj_add_flag(lock, LV_OBJ_FLAG_HIDDEN); }
static void set_opa(void *o, int32_t v) { lv_obj_set_style_opa(o, (lv_opa_t)v, 0); }

void lock_dismiss(void)
{
    if (!locked) return;
    locked = 0;
    gif_run(0);                                               /* deja de decodificar el GIF */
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

/* Al abrir la app: busca el GIF y deja lista la pantalla de bloqueo (oculta), así apagar es instantáneo. */
void lock_init(void)
{
    find_lock_image();
    lock = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(lock);
    lv_obj_set_size(lock, SCREEN_SIZE, SCREEN_SIZE);
    lv_obj_set_style_bg_color(lock, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(lock, LV_OPA_COVER, 0);
    lv_obj_add_flag(lock, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_HIDDEN);   /* lo de atrás no recibe toques */
    lv_obj_clear_flag(lock, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(lock, lock_cb, LV_EVENT_ALL, NULL);
    if (gif_path[0]) {
        char src[1040];
        snprintf(src, sizeof src, "%c:%s", LV_FS_STDIO_LETTER, gif_path);   /* LVGL lee el archivo por su sistema stdio */
        size_t l = strlen(gif_path);
        if (!strcasecmp(gif_path + l - 4, ".gif")) { gif = lv_gif_create(lock); lv_gif_set_src(gif, src); }
        else { gif = lv_img_create(lock); lv_img_set_src(gif, src); }
        lv_obj_center(gif);
        lv_obj_clear_flag(gif, LV_OBJ_FLAG_CLICKABLE);
        gif_run(0);
    }
    hint = lv_label_create(lock);
    lv_label_set_text(hint, tr(S_SWIPE_BACK));
    lv_obj_set_style_text_font(hint, font_small, 0);
    lv_obj_set_style_text_color(hint, lv_color_white(), 0);
    lv_obj_set_style_text_opa(hint, LV_OPA_70, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -26);
}

/* Al apagar la pantalla: muestra la de bloqueo en el primer cuadro, con la animación en pausa. */
void lock_activate(void)
{
    if (!lock) lock_init();
    lv_anim_del(lock, set_opa);
    lv_obj_set_style_opa(lock, LV_OPA_COVER, 0);
    lv_obj_clear_flag(lock, LV_OBJ_FLAG_HIDDEN);
    if (gif && !strcasecmp(gif_path + strlen(gif_path) - 4, ".gif")) lv_gif_restart(gif);
    gif_run(0);
    locked = 1;
}

/* Al encender la pantalla: arranca la animación del GIF. */
void lock_wake(void) { if (locked) gif_run(1); }

int lock_is_active(void) { return locked; }
