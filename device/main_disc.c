/* Arranque en el Snowsky Disc: framebuffer 360×360 (rotado 180°), táctil cst816t y botones físicos.
 * - Botón de encendido (pulsación corta): apaga/enciende la pantalla.
 * - Volumen +/−: toque = volumen de 2 en 2 (con indicador); mantener = canción siguiente/anterior.
 * - Play (corto): pausa/reanudar; largo o doble: siguiente canción.
 * - Mantener el encendido ~3 s: el firmware cierra la app y vuelve al sistema original.
 * La biblioteca se lee de la tarjeta (/tmp/sdcard/Music o /tmp/sdcard) y la caché queda junto a la app. */
#include "app.h"
#include "player.h"
#include "bt.h"
#include "disc_hw.h"
#include "fbdev.h"
#include "evdev.h"

#include <fcntl.h>
#include <glob.h>
#include <libgen.h>
#include <limits.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define TOUCH_NAME "cst816t"
#define TF_ROOT "/tmp/sdcard"

static lv_color_t pixels[SCREEN_SIZE * SCREEN_SIZE];
static volatile sig_atomic_t exiting;
static int screen_off;
static unsigned int saved_brightness = 60;

static void on_signal(int s) { (void)s; exiting = 1; }

/* unplug_disc.c: pausa al sacar el cable de audio o al cortarse la corriente USB */
void unplug_init(const char *settings_path);
void unplug_poll(void);
void avrcp_init(void);   /* avrcp_disc.c: lo que suena, para el parlante Bluetooth */

static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static int open_touch(void)
{
    glob_t g = {0};
    int ok = 0;
    if (glob("/dev/input/event*", 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc && !ok; i++) {
            char name[64] = {0};
            int fd = open(g.gl_pathv[i], O_RDONLY | O_CLOEXEC);
            if (fd < 0) continue;
            int r = ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
            close(fd);
            if (r > 0 && strcmp(name, TOUCH_NAME) == 0) ok = evdev_set_file(g.gl_pathv[i]);
        }
    }
    globfree(&g);
    return ok;
}

static void read_touch(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    data->continue_reading = evdev_read(drv, data);
    if (screen_off) data->state = LV_INDEV_STATE_RELEASED;
    else app_touch_filter(data, 1);
}

static void set_screen(int on)
{
    if (on == !screen_off) return;
    if (!on) {
        disc_hw_backlight_get(&saved_brightness);
        if (saved_brightness < 5) saved_brightness = 60;
        disc_hw_touch_set_awake(0);
        disc_hw_screen_set(0);
        screen_off = 1;
    } else {
        disc_hw_screen_set(saved_brightness);
        disc_hw_touch_set_awake(1);
        screen_off = 0;
        lv_obj_invalidate(lv_scr_act());
    }
}

/* Códigos crudos del driver (tabla de libdisc_hw): el primero de cada botón es la pulsación corta;
 * los otros dos son pulsación larga y doble (no se sabe cuál es cuál). Encendido largo lo maneja el firmware.
 * Vol +/−: toque = volumen. Para los otros códigos se decide por tiempo: si a los 300 ms el botón sigue
 * presionado es "mantener" → canción siguiente/anterior; si ya se soltó eran toques seguidos → volumen. */
static struct { unsigned int code; int dir, released; uint32_t t; } vol_pending;

static void vol_pending_tick(void)
{
    if (!vol_pending.code || now_ms() - vol_pending.t < 300) return;
    if (vol_pending.released) {                        /* toques seguidos: solo volumen (dos pasos) */
        printf("vol %u: toques seguidos -> volumen\n", vol_pending.code);
        app_volume_step(4 * vol_pending.dir);
    } else {                                           /* sigue presionado: cambiar de canción */
        printf("vol %u: mantener -> %s\n", vol_pending.code, vol_pending.dir > 0 ? "siguiente" : "anterior");
        if (vol_pending.dir > 0) player_next(); else player_prev();
    }
    vol_pending.code = 0;
}

/* Diagnóstico: cuántos cuadros por segundo dibuja la pantalla cuando algo se anima (p. ej. el disco girando).
 * Se registran solo los primeros informes para no llenar log.txt. */
static void frame_monitor(lv_disp_drv_t *drv, uint32_t ms, uint32_t px)
{
    (void)drv; (void)px;
    static uint32_t start, frames, total, worst;
    static int reports;
    uint32_t now = now_ms();
    if (reports >= 12) return;
    if (!start || now - start > 6000) { start = now; frames = total = worst = 0; }   /* tras una pausa, empezar de nuevo */
    frames++; total += ms; if (ms > worst) worst = ms;
    if (now - start >= 5000) {
        printf("pantalla: %.1f cuadros/s, %u ms por cuadro (máx %u)\n",
               frames * 1000.0 / (now - start), total / frames, worst);
        reports++; start = 0;
    }
}

static void poll_keys(int fd)
{
    unsigned int code; int value;
    while (fd >= 0 && disc_hw_keys_read(fd, &code, &value) == 1) {
        printf("tecla %u valor %d t=%u\n", code, value, now_ms());
        if (value == 0) { if (vol_pending.code == code) vol_pending.released = 1; continue; }   /* soltar */
        if (value != 1) continue;                         /* repeticiones del driver: se ignoran */
        switch (code) {
        case 259: case 265:                               /* encendido corto (el driver alterna estos dos códigos) */
            if (!screen_off) { lock_activate(); lv_refr_now(NULL); set_screen(0); }   /* apagar: deja lista la de bloqueo */
            else { set_screen(1); lock_wake(); }          /* encender: se ve el GIF de bloqueo */
            break;
        case 251: app_volume_step(2); break;              /* Vol + corto */
        case 252: app_volume_step(-2); break;             /* Vol − corto */
        case 263: case 266: case 262: case 267:           /* Vol largo o doble: se decide en vol_pending_tick */
            vol_pending.code = code;
            vol_pending.dir = (code == 263 || code == 266) ? 1 : -1;
            vol_pending.released = 0;
            vol_pending.t = now_ms();
            break;
        case 250: app_play_key(); break;                  /* Play corto: pausa/reanudar */
        case 268: case 269: player_next(); break;         /* Play largo/doble: siguiente */
        default: break;
        }
    }
}

int main(void)
{
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);

    /* rutas: la caché vive junto al ejecutable, en la tarjeta */
    char exe[PATH_MAX] = {0}, appdir[PATH_MAX], cache[PATH_MAX + 16], music[PATH_MAX];
    if (readlink("/proc/self/exe", exe, sizeof exe - 1) <= 0) strcpy(exe, "./disc_albums");
    snprintf(appdir, sizeof appdir, "%s", dirname(exe));
    snprintf(cache, sizeof cache, "%s/cache", appdir);
    char logp[PATH_MAX + 16];
    snprintf(logp, sizeof logp, "%s/log.txt", appdir);
    if (freopen(logp, "w", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);   /* diagnóstico en la tarjeta */
    dup2(fileno(stderr), fileno(stdout));
    setvbuf(stdout, NULL, _IOLBF, 0);
    struct stat st;
    snprintf(music, sizeof music, "%s", stat(TF_ROOT "/Music", &st) == 0 ? TF_ROOT "/Music" : TF_ROOT);

    int fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    struct fb_var_screeninfo original;
    if (fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &original) < 0) { perror("fb0"); return 1; }
    if (!open_touch()) { fprintf(stderr, "No se encontró el táctil\n"); return 1; }

    lv_init();
    fbdev_init();
    if (!fbdev_is_ready()) { fprintf(stderr, "framebuffer no disponible\n"); return 1; }

    static lv_disp_draw_buf_t db;
    lv_disp_draw_buf_init(&db, pixels, NULL, SCREEN_SIZE * SCREEN_SIZE);
    static lv_disp_drv_t dd;
    lv_disp_drv_init(&dd);
    dd.draw_buf = &db;
    dd.flush_cb = fbdev_flush;
    dd.hor_res = dd.ver_res = SCREEN_SIZE;
    dd.rotated = LV_DISP_ROT_180;
    dd.sw_rotate = 1;
    dd.monitor_cb = frame_monitor;
    lv_disp_drv_register(&dd);

    static lv_indev_drv_t id;
    lv_indev_drv_init(&id);
    id.type = LV_INDEV_TYPE_POINTER;
    id.read_cb = read_touch;
    lv_indev_drv_register(&id);

#ifndef APP_VERSION
#define APP_VERSION "dev"
#endif
    printf("Disc Albums %s\nMúsica: %s\nCaché: %s\n", APP_VERSION, music, cache);
    bt_init(appdir);
    avrcp_init();
    app_create_scanning(music, cache);
    char settings[PATH_MAX + 32];
    snprintf(settings, sizeof settings, "%s/settings.txt", cache);
    unplug_init(settings);

    int keys = disc_hw_keys_open();
    uint32_t prev = now_ms();
    while (!exiting && !app_exit_requested() && fbdev_is_ready()) {
        uint32_t t = now_ms();
        lv_tick_inc(t - prev);
        prev = t;
        poll_keys(keys);
        vol_pending_tick();
        unplug_poll();
        if (!screen_off) lv_timer_handler();
        usleep(5000);
    }

    bt_stop();                         /* apaga el Bluetooth que encendió la app */
    player_shutdown();                 /* cierra el PCM y luego la sesión del DAC */
    if (keys >= 0) close(keys);
    set_screen(1);
    evdev_close();
    fbdev_exit();
    ioctl(fb, FBIOPAN_DISPLAY, &original);
    close(fb);
    return 0;
}
