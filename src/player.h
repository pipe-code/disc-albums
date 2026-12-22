/* Reproductor: cola = un álbum completo desde la pista elegida, en orden o aleatoria (shuffle).
 * Implementaciones: device/player_disc.c (decodificador de FiiO + DAC) y sim/player_sim.c (simulado). */
#ifndef DISC_ALBUMS_PLAYER_H
#define DISC_ALBUMS_PLAYER_H

typedef enum { PL_STOPPED, PL_PLAYING, PL_PAUSED } pl_state;

typedef struct {
    pl_state state;
    int album, track, ntracks;   /* índices en la biblioteca y en el álbum */
    int pos, dur;                /* segundos */
    int pos_ms;                  /* posición fina, para sincronizar la letra */
    int volume;                  /* 0–100 */
    int error;                   /* != 0 si la última pista no se pudo reproducir */
    int shuffle;                 /* 1 = orden aleatorio */
    int repeat;                  /* REPEAT_OFF / REPEAT_ALL (el álbum) / REPEAT_ONE (la canción) */
} player_info;

void player_init(const char *music_root, const char *settings_path);
#define PLAYER_FROM_START (-1)       /* empezar el álbum: la pista 1, o una al azar con shuffle */
void player_play_album(int album_index, int start_track);
enum { REPEAT_OFF, REPEAT_ALL, REPEAT_ONE };
void player_set_repeat(int mode);  /* también se guarda en settings.txt */
void player_set_shuffle(int on);   /* se guarda en settings.txt; la pista actual sigue sonando */
void player_toggle(void);
void player_next(void);
void player_prev(void);
void player_seek(int seconds);
void player_set_volume(int percent);
void player_get(player_info *out);
void player_shutdown(void);
void player_set_output(const char *bt_addr);   /* NULL o "" = cable (DAC); si no, el dispositivo Bluetooth */
int player_output_is_bt(void);

#endif
