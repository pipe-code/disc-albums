#ifndef DISC_ALBUMS_SCAN_H
#define DISC_ALBUMS_SCAN_H

/* done/total cuentan solo los álbumes nuevos o modificados; name == NULL al terminar */
typedef void (*scan_progress_fn)(int done, int total, const char *name, void *ud);

/* Escanea music_root y escribe la caché en cache_dir. Devuelve el número de álbumes. */
int scan_library(const char *music_root, const char *cache_dir, scan_progress_fn progress, void *ud);

/* Letra incrustada en un FLAC (LYRICS); malloc o NULL */
char *flac_read_lyrics(const char *path);

#endif
