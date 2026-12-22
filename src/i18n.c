/* Textos de la interfaz en inglés y español.
 * Idioma: 1) "lang=en|es" en settings.txt (junto a la caché); 2) idioma del sistema del Disc
 * (configuración de solo lectura); 3) variable DISC_LANG (simulador); 4) inglés. */
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static int lang;   /* 0 = inglés, 1 = español */

static const char *const strings[S_COUNT][2] = {
    [S_SEARCHING]      = { "Looking for albums…",        "Buscando álbumes…" },
    [S_READING]        = { "Reading library… %d of %d",  "Leyendo la biblioteca… %d de %d" },
    [S_VOLUME]         = { "Volume %d",                  "Volumen %d" },
    [S_EXIT_TITLE]     = { "Exit Disc Albums?",          "¿Salir de Disc Albums?" },
    [S_EXIT_STOPPED]   = { "You'll go back to the Disc home screen", "Volverás al inicio del Disc" },
    [S_EXIT_PLAYING]   = { "The music will stop",        "La música se detendrá" },
    [S_CANCEL]         = { "Cancel",                     "Cancelar" },
    [S_EXIT]           = { "Exit",                       "Salir" },
    [S_PLAYLIST_N]     = { "Playlist · %d songs",        "Playlist · %d canciones" },
    [S_DISC_N]         = { "DISC %d",                    "DISCO %d" },
    [S_NO_LYRICS]      = { "No lyrics",                  "Sin letra" },
    [S_OUT_TITLE]      = { "Audio output",               "Salida de audio" },
    [S_OUT_WIRED]      = { "Headphones (wired)",         "Audífonos (cable)" },
    [S_OUT_WIRED_SHORT]= { "Wired",                      "Cable" },
    [S_BT_STARTING]    = { "Turning on Bluetooth…",      "Encendiendo Bluetooth…" },
    [S_BT_SEARCHING]   = { "Searching…",                 "Buscando…" },
    [S_BT_TAP]         = { "Tap a device to connect",    "Toca un dispositivo para conectar" },
    [S_BT_PAIRING]     = { "Pairing…",                   "Emparejando…" },
    [S_BT_CONNECTING]  = { "Connecting…",                "Conectando…" },
    [S_BT_CONNECTED]   = { "Connected",                  "Conectado" },
    [S_BT_PAIRED]      = { "Paired",                     "Emparejado" },
    [S_BT_ERR_PAIR]    = { "Couldn't pair. Is it in pairing mode?", "No se pudo emparejar. ¿Está en modo de emparejamiento?" },
    [S_BT_ERR_CONNECT] = { "Couldn't connect",           "No se pudo conectar" },
    [S_BT_UNAVAILABLE] = { "Bluetooth unavailable",      "Bluetooth no disponible" },
    [S_BT_NONE]        = { "No devices found",           "No se encontraron dispositivos" },
    [S_BT_RESCAN]      = { "Search again",               "Buscar de nuevo" },
    [S_FILTER_TITLE]   = { "Filter",                     "Filtrar" },
    [S_FILTER_ARTIST]  = { "Artist",                     "Artista" },
    [S_FILTER_GENRE]   = { "Genre",                      "Género" },
    [S_FILTER_ALL]     = { "All albums",                 "Todos los álbumes" },
    [S_SHUFFLE_PLAY]   = { "Shuffle play",               "Reproducción aleatoria" },
};

const char *tr(str_id id) { return (id >= 0 && id < S_COUNT) ? strings[id][lang] : ""; }
int i18n_lang(void) { return lang; }

static int from_code(const char *v)
{
    while (*v == ' ' || *v == '"') v++;
    /* el Disc guarda el idioma como número; 5 = español (comprobado en un Disc en español) */
    if (*v >= '0' && *v <= '9') return atoi(v) == 5 ? 1 : -1;
    if (!strncasecmp(v, "es", 2) || !strncasecmp(v, "spa", 3)) return 1;
    if (!strncasecmp(v, "en", 2)) return 0;
    return -1;
}

/* Busca en la configuración del Disc una columna de idioma (solo lectura). */
static int from_system(void)
{
    FILE *q = popen("sqlite3 -readonly -header -separator '|' /usr/data/fiio/db/sysconfig.db "
                    "'SELECT * FROM SYSCONFIG LIMIT 1' 2>/dev/null", "r");
    if (!q) return -1;
    char head[4096] = "", row[4096] = "";
    if (!fgets(head, sizeof head, q)) head[0] = 0;
    if (!fgets(row, sizeof row, q)) row[0] = 0;
    pclose(q);
    head[strcspn(head, "\r\n")] = 0;
    row[strcspn(row, "\r\n")] = 0;
    if (!head[0]) return -1;
    char *hs, *rs;
    char *h = strtok_r(head, "|", &hs), *r = strtok_r(row, "|", &rs);
    int found = -1;
    while (h) {
        if (strcasestr(h, "LANG")) {
            printf("idioma del sistema: %s=%s\n", h, r ? r : "");
            if (r) found = from_code(r);
            break;
        }
        h = strtok_r(NULL, "|", &hs);
        r = strtok_r(NULL, "|", &rs);
    }
    return found;
}

void i18n_init(const char *settings_path)
{
    int l = -1;
    FILE *f = settings_path ? fopen(settings_path, "r") : NULL;
    char line[128];
    while (f && fgets(line, sizeof line, f))
        if (!strncmp(line, "lang=", 5)) l = from_code(line + 5);
    if (f) fclose(f);
    if (l < 0) l = from_system();
    if (l < 0 && getenv("DISC_LANG")) l = from_code(getenv("DISC_LANG"));
    lang = l < 0 ? 0 : l;
    printf("idioma de la interfaz: %s\n", lang ? "español" : "English");
}
