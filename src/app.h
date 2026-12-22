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
    char *id, *album, *artist, *year, *folder, *genre;
    int ntracks;
    int playlist;          /* 1 = playlist: sus pistas vienen de varios álbumes */
    track_t *tracks;       /* se carga al abrir el álbum */
    lv_img_dsc_t *cover[4]; /* portada completa + 3 versiones aplastadas; se cargan al entrar en pantalla */
} album_t;

/* library.c */
int lib_load(const char *root);
const char *lib_dir(void);          /* carpeta de la caché */
int lib_count(void);
album_t *lib_get(int i);
extern const int cover_levels[4];   /* anchos: 168, 84, 42, 21 (alto siempre 168) */
const lv_img_dsc_t *lib_cover(int i, int level);
const track_t *lib_tracks(int i, int *n);

/* Filtro del carrusel: una "vista" con los índices de los álbumes que pasan el filtro.
 * Las funciones lib_* de arriba usan siempre el índice real del álbum. */
typedef enum { FILTER_NONE, FILTER_ARTIST, FILTER_GENRE } filter_kind;
void lib_set_filter(filter_kind kind, const char *value);
filter_kind lib_filter_kind(void);
const char *lib_filter_value(void);
int lib_view_count(void);
int lib_view_index(int pos);          /* posición en el carrusel → índice real */
int lib_view_find(int index);         /* índice real → posición en el carrusel (-1 si no está) */
const char *lib_field(int i, filter_kind kind);   /* artista o género del álbum (NULL en playlists) */
void lib_keep_view_covers(int center, int radius); /* center y radius en posiciones del carrusel */

/* fonts */
extern const lv_font_t *font_title, *font_body, *font_small, *font_list;
void fonts_init(void);

/* coverflow.c */
void coverflow_create(void);
void coverflow_show(void);
void coverflow_step(int delta);
void coverflow_activate(void);

/* filter_ui.c: panel para filtrar el carrusel (se abre deslizando hacia abajo) */
void filter_screen_open(void);
void filter_screen_close(void);
int filter_screen_is_open(void);
int coverflow_current(void);                    /* índice real del álbum del centro */
void coverflow_refilter_keep(int keep_index);  /* el filtro cambió: rehacer el carrusel, quedándose en ese álbum si se puede */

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

/* status_ui.c: batería y brillo arriba del carrusel */
void status_create(lv_obj_t *parent);
int status_popup_close(void);   /* 1 si había una ventanita de brillo abierta */

/* lockscreen.c */
void lock_init(void);         /* al abrir la app: busca el GIF una vez */
void lock_activate(void);     /* al apagar la pantalla */
void lock_wake(void);         /* al encender la pantalla */
void lock_dismiss(void);
int lock_is_active(void);

void app_create(const char *data_root);                                /* datos ya generados */
void app_create_scanning(const char *music_root, const char *cache_dir); /* escanea y luego muestra */

#endif
