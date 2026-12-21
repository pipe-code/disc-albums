/* Disc Álbumes: navegador de álbumes tipo "carrusel de portadas" para el FiiO Snowsky Disc.
 * Código compartido entre el simulador (SDL en Mac) y el aparato (fbdev/evdev). */
#ifndef DISC_ALBUMS_APP_H
#define DISC_ALBUMS_APP_H

#include "lvgl.h"

#define SCREEN_SIZE 360
#define COVER_SIZE 168

typedef struct {
    int disc, track;
    char *title, *duration, *file;
    char *artist;          /* artista de la pista (se muestra en playlists) */
} track_t;

typedef struct {
    char *id, *album, *artist, *year, *folder;
    int ntracks;
    int playlist;          /* 1 = playlist: sus pistas vienen de varios álbumes */
    track_t *tracks;       /* se carga al abrir el álbum */
    lv_img_dsc_t *cover[4]; /* portada completa + 3 versiones aplastadas; se cargan al entrar en pantalla */
} album_t;

/* library.c */
int lib_load(const char *root);
int lib_count(void);
album_t *lib_get(int i);
extern const int cover_levels[4];   /* anchos: 168, 84, 42, 21 (alto siempre 168) */
const lv_img_dsc_t *lib_cover(int i, int level);
void lib_keep_covers(int center, int radius);
const track_t *lib_tracks(int i, int *n);

/* fonts */
extern const lv_font_t *font_title, *font_body, *font_small, *font_list;
void fonts_init(void);

/* coverflow.c */
void coverflow_create(void);
void coverflow_show(void);
void coverflow_step(int delta);
void coverflow_activate(void);

/* tracklist.c */
void tracklist_open(int album_index);
void tracklist_back(void);
int tracklist_is_open(void);

/* nowplaying.c */
void nowplaying_open(void);
int nowplaying_is_open(void);
void nowplaying_forget_screen(lv_obj_t *s);

/* app.c */
extern char app_music_root[512];   /* carpeta de música (para leer letras) */
void app_show_volume(int percent);
void app_volume_step(int delta);
void app_play_key(void);
void app_back(void);                                   /* atrás: reproductor → lista → carrusel → salir */
void app_touch_filter(lv_indev_data_t *d, int rot180); /* gesto desde el borde izquierdo */
int app_exit_requested(void);
void nowplaying_back(void);

/* output_ui.c: pantalla "Salida de audio" */
void output_screen_open(void);
void output_screen_close(void);
int output_screen_is_open(void);

/* lockscreen.c */
void lock_init(void);         /* al abrir la app: busca el GIF una vez */
void lock_activate(void);     /* al apagar la pantalla */
void lock_wake(void);         /* al encender la pantalla */
void lock_dismiss(void);
int lock_is_active(void);

void app_create(const char *data_root);                                /* datos ya generados */
void app_create_scanning(const char *music_root, const char *cache_dir); /* escanea y luego muestra */

#endif
