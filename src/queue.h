/* Orden de reproducción de la cola (un álbum o playlist): normal o aleatorio.
 * Lo usan los dos reproductores (device/player_disc.c y sim/player_sim.c); no tiene bloqueo propio. */
#ifndef DISC_ALBUMS_QUEUE_H
#define DISC_ALBUMS_QUEUE_H

void queue_build(int ntracks, int first, int shuffle);   /* "first" va primero; con shuffle, el resto al azar */
int queue_random_start(int ntracks);                      /* pista al azar para empezar */
int queue_after(int track);                               /* -1 = fin de la cola */
int queue_before(int track);                              /* -1 = ya es la primera */
int queue_restart(int ntracks, int shuffle);              /* repetir el álbum: nueva vuelta (otro orden si hay shuffle) */

#endif
