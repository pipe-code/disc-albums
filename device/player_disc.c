/* Motor de reproducción en el Disc.
 * - Decodifica con /usr/lib/libfiio_decoder.so (el mismo del reproductor original), cargado con dlopen
 *   como en el ejemplo oficial de FiiO. Entrega PCM estéreo de 32 bits listo para el DAC.
 * - Salida: sesión DAC de libdisc_hw + PCM hw:0,3 (S32_LE, 2 canales) con tinyalsa.
 * - Si dos pistas seguidas tienen la misma frecuencia, el PCM sigue abierto (sin silencio entre pistas).
 * - Pausa: silencia el DAC y detiene el PCM (sin chasquidos); al reanudar, lo prepara de nuevo. */
#define MAKE_NEW_FIIO_DECODER
#include "fiio_decoder.h"
#include "player.h"
#include "app.h"
#include "disc_hw.h"
#include "pcm.h"
#include "queue.h"
#include "eq_disc.h"

#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define BLOCK_FRAMES 1024

static struct {
    void *lib;
    __typeof__(wzInitAllFileHandle) *init;
    __typeof__(WzCloseAllFileHandle) *shutdown;
    __typeof__(GetAudioMediaInfo) *info;
    __typeof__(AudioCodecOpen) *open;
    __typeof__(AudioCodecRead) *read;
    __typeof__(AudioCodecSeek) *seek;
    __typeof__(AudioCodecClose) *close;
} dec;

static pthread_t thread;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static char music[512], settings[600];

/* estado compartido (protegido por mu) */
static player_info info = { .state = PL_STOPPED, .album = -1, .track = -1, .volume = 30 };
static int req_track = -1;         /* salto pedido a otra pista */
static int req_seek = -1;          /* segundos */
static int quit;
static int vol_dirty;

/* solo del hilo de audio */
static disc_hw_audio *dac;
static struct pcm *pcm;
static unsigned int pcm_rate;

/* Volumen: 0 % = silencio; si no, atenuación del propio DAC (0,5 dB por paso) hasta 0 dB al 100 %,
 * el mismo máximo que el reproductor original. Pendiente 1,6: nuestro 50 suena como el 50 del original
 * (antes, con 1,2, nuestro 34 sonaba como su 50). */
static unsigned int attenuation(int pct) { return pct <= 0 ? 255 : (unsigned int)((100 - pct) * 8 / 5); }

/* volumen de cada salida: el del cable (DAC) y el del Bluetooth son independientes, como en un teléfono */
static int vol_wired = 30, vol_bt = 80;

/* reescribe settings.txt cambiando solo volúmenes y shuffle (conserva "lang=" y otras opciones) */
static void save_settings(void)
{
    char keep[1024] = "", line[256];
    pthread_mutex_lock(&mu);
    int vw = vol_wired, vb = vol_bt, sh = info.shuffle, rp = info.repeat;
    pthread_mutex_unlock(&mu);
    FILE *f = fopen(settings, "r");
    while (f && fgets(line, sizeof line, f))
        if (strncmp(line, "volume", 6) && strncmp(line, "shuffle=", 8) && strncmp(line, "repeat=", 7) && strlen(keep) + strlen(line) < sizeof keep - 1)
            strcat(keep, line);
    if (f) fclose(f);
    f = fopen(settings, "w");
    if (f) { fputs(keep, f); fprintf(f, "volume=%d\nvolume_bt=%d\nshuffle=%d\nrepeat=%d\n", vw, vb, sh, rp); fclose(f); }
}

static void load_settings(void)
{
    FILE *f = fopen(settings, "r");
    char line[128]; int v;
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "volume=%d", &v) == 1 && v >= 0 && v <= 100) info.volume = vol_wired = v;
        else if (sscanf(line, "volume_bt=%d", &v) == 1 && v >= 0 && v <= 100) vol_bt = v;
        else if (sscanf(line, "shuffle=%d", &v) == 1) info.shuffle = v != 0;
        else if (sscanf(line, "repeat=%d", &v) == 1 && v >= REPEAT_OFF && v <= REPEAT_ONE) info.repeat = v;
    if (f) fclose(f);
}

static int load_decoder(void)
{
    dec.lib = dlopen("/usr/lib/libfiio_decoder.so", RTLD_NOW | RTLD_LOCAL);
    if (!dec.lib) { fprintf(stderr, "decoder: %s\n", dlerror()); return -1; }
    dec.init = dlsym(dec.lib, "wzInitAllFileHandle");
    dec.shutdown = dlsym(dec.lib, "WzCloseAllFileHandle");
    dec.info = dlsym(dec.lib, "GetAudioMediaInfo");
    dec.open = dlsym(dec.lib, "AudioCodecOpen");
    dec.read = dlsym(dec.lib, "AudioCodecRead");
    dec.seek = dlsym(dec.lib, "AudioCodecSeek");
    dec.close = dlsym(dec.lib, "AudioCodecClose");
    if (!dec.init || !dec.shutdown || !dec.info || !dec.open || !dec.read || !dec.close) return -1;
    return 0;
}

static void free_info(struct MediaInfo *m)
{
    if (!m) return;
    free(m->title); free(m->artist); free(m->album); free(m->style); free(m->album_artist);
    free(m->data); free(m->disc); free(m->track); free(m->lrc); free(m->cue_sheet); free(m);
}

/* ---- salida Bluetooth: PCM de BlueALSA a través de la alsa-lib del firmware ---- */
static struct {
    void *lib;
    int (*open)(void **pcm, const char *name, int stream, int mode);
    int (*set_params)(void *pcm, int format, int access, unsigned int channels, unsigned int rate,
                      int soft_resample, unsigned int latency_us);
    long (*writei)(void *pcm, const void *buf, unsigned long frames);
    int (*recover)(void *pcm, int err, int silent);
    int (*drop)(void *pcm);
    int (*prepare)(void *pcm);
    int (*close)(void *pcm);
} alsa;
static void *bt_pcm;                 /* PCM de BlueALSA abierto */
static char bt_open_addr[18];        /* a qué dispositivo apunta */
static char bt_addr[18];             /* salida elegida ("" = cable); protegido por mu */
static int route_dirty;              /* cambió la salida: cerrar y reabrir (protegido por mu) */

static int load_alsa(void)
{
    if (alsa.lib) return 0;
    alsa.lib = dlopen("libasound.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!alsa.lib) { fprintf(stderr, "libasound: %s\n", dlerror()); return -1; }
    alsa.open = dlsym(alsa.lib, "snd_pcm_open");
    alsa.set_params = dlsym(alsa.lib, "snd_pcm_set_params");
    alsa.writei = dlsym(alsa.lib, "snd_pcm_writei");
    alsa.recover = dlsym(alsa.lib, "snd_pcm_recover");
    alsa.drop = dlsym(alsa.lib, "snd_pcm_drop");
    alsa.prepare = dlsym(alsa.lib, "snd_pcm_prepare");
    alsa.close = dlsym(alsa.lib, "snd_pcm_close");
    if (!alsa.open || !alsa.set_params || !alsa.writei || !alsa.recover || !alsa.drop || !alsa.prepare || !alsa.close) {
        fprintf(stderr, "libasound: faltan funciones\n");
        dlclose(alsa.lib); alsa.lib = NULL;
        return -1;
    }
    return 0;
}

static int output_is_open(void) { return pcm != NULL || bt_pcm != NULL; }

/* Descarta el audio pendiente (saltar/adelantar). El PCM del DAC se cierra (reutilizarlo tras vaciarlo
 * lo dejaba desbocado); el de Bluetooth solo se vacía, para no cortar el enlace con el parlante. */
static void flush_output(void)
{
    if (bt_pcm) { alsa.drop(bt_pcm); alsa.prepare(bt_pcm); return; }
    if (pcm) { disc_hw_audio_set_mute(dac, 1); pcm_close(pcm); pcm = NULL; pcm_rate = 0; }
}

static void close_pcm(void)
{
    if (pcm) { pcm_close(pcm); pcm = NULL; }
    if (bt_pcm) { alsa.drop(bt_pcm); alsa.close(bt_pcm); bt_pcm = NULL; bt_open_addr[0] = 0; }
    pcm_rate = 0;
}

/* volumen por Bluetooth (el DAC no participa): ganancia digital, 0,3 dB por paso; 100 % = señal completa */
static int32_t bt_gain_q16(int pct)
{
    if (pct <= 0) return 0;
    return (int32_t)(65536.0 * pow(10.0, -(100 - pct) * 0.3 / 20.0));
}

void player_set_output(const char *addr)
{
    pthread_mutex_lock(&mu);
    char want[18] = "";
    if (addr) snprintf(want, sizeof want, "%s", addr);
    if (strcmp(want, bt_addr)) {
        snprintf(bt_addr, sizeof bt_addr, "%s", want);
        info.volume = want[0] ? vol_bt : vol_wired;      /* cada salida recuerda su volumen */
        vol_dirty = 1;
        route_dirty = 1;
        printf("salida de audio: %s\n", want[0] ? want : "cable");
        pthread_cond_broadcast(&cv);
    }
    pthread_mutex_unlock(&mu);
}

int player_output_is_bt(void)
{
    pthread_mutex_lock(&mu);
    int r = bt_addr[0] != 0;
    pthread_mutex_unlock(&mu);
    return r;
}

/* filtro digital y DRE elegidos en el reproductor original (-1 = no se pudo leer) */
static int stock_filter = -1, stock_dre = -1;

static void read_stock_config(void)
{
    FILE *q = popen("sqlite3 -readonly -header -separator '|' /usr/data/fiio/db/sysconfig.db "
                    "'SELECT FILTER_TYPE, DRE_STATUS FROM SYSCONFIG LIMIT 1' 2>/dev/null", "r");
    char head[256] = "", row[256] = "";
    if (!q) return;
    if (!fgets(head, sizeof head, q)) head[0] = 0;
    if (!fgets(row, sizeof row, q)) row[0] = 0;
    pclose(q);
    int f, d;
    if (sscanf(row, "%d|%d", &f, &d) == 2) {
        if (f >= 0 && f <= 5) stock_filter = f;
        if (d == 0 || d == 1) stock_dre = d;
    }
    printf("filtro del original: %d, DRE: %d\n", stock_filter, stock_dre);
    /* ecualizador del Disc (solo lectura): EQ_TYPE de SYSCONFIG = STYLE_PRESET de la fila de PEQ con las bandas */
    q = popen("T=$(sqlite3 -readonly /usr/data/fiio/db/sysconfig.db 'SELECT EQ_TYPE FROM SYSCONFIG LIMIT 1'); echo \"$T\"; "
              "[ \"$T\" -gt 0 ] 2>/dev/null && sqlite3 -readonly -separator '|' /usr/data/fiio/db/song.db "
              "\"SELECT MASTER_GAIN, PARAMS_JSON FROM PEQ WHERE STYLE_PRESET=$T AND PARAMS_JSON IS NOT NULL ORDER BY ID DESC LIMIT 1\" 2>/dev/null", "r");
    if (q) {
        static char line[8192];
        int type = -1;
        if (fgets(line, sizeof line, q)) type = atoi(line);
        line[0] = 0;
        if (!fgets(line, sizeof line, q)) line[0] = 0;
        pclose(q);
        char *bar = strchr(line, '|');
        if (type > 0 && bar && eq_set(atof(line), bar + 1) > 0) {
            char d[700];
            eq_describe(d, sizeof d);
            printf("ecualizador del Disc (perfil %d): %s\n", type, d);
        } else
            printf("ecualizador del Disc: %s\n", type == 0 ? "apagado" : type > 0 ? "perfil sin bandas guardadas (no se aplica)" : "no se pudo leer");
    }
}

/* deja el DAC y el PCM listos a la frecuencia pedida */
static int output_for_rate(unsigned int rate, int vol)
{
    if (!dac) {
        int r = disc_hw_audio_open(&dac, rate);
        if (r != 0) { fprintf(stderr, "disc_hw_audio_open: %d\n", r); dac = NULL; return -1; }
    }
    char want[18];
    pthread_mutex_lock(&mu);
    snprintf(want, sizeof want, "%s", bt_addr);
    pthread_mutex_unlock(&mu);
    if (want[0]) {                                        /* salida Bluetooth */
        if (bt_pcm && pcm_rate == rate && !strcmp(bt_open_addr, want)) return 0;
        close_pcm();
        disc_hw_audio_set_mute(dac, 1);                   /* el DAC queda en silencio */
        if (load_alsa() != 0) return -1;
        char name[96];
        snprintf(name, sizeof name, "bluealsa:SRV=org.bluealsa,DEV=%s,PROFILE=a2dp", want);
        int r = alsa.open(&bt_pcm, name, 0 /* PLAYBACK */, 0);
        if (r < 0) { fprintf(stderr, "bluealsa %s: %d\n", want, r); bt_pcm = NULL; return -1; }
        /* S32_LE intercalado; el "plug" de BlueALSA convierte formato y frecuencia al códec */
        r = alsa.set_params(bt_pcm, 10 /* S32_LE */, 3 /* RW_INTERLEAVED */, 2, rate, 1, 300000);
        if (r < 0) { fprintf(stderr, "bluealsa set_params: %d\n", r); alsa.close(bt_pcm); bt_pcm = NULL; return -1; }
        snprintf(bt_open_addr, sizeof bt_open_addr, "%s", want);
        pcm_rate = rate;
        printf("salida Bluetooth abierta (%u Hz)\n", rate);
        return 0;
    }
    if (pcm && pcm_rate == rate) return 0;
    close_pcm();
    disc_hw_audio_set_mute(dac, 1);
    if (disc_hw_audio_set_rate(dac, rate) != 0) return -1;
    /* el filtro se cambia con el PCM cerrado (lo pide el SDK) */
    if (stock_filter >= 0) disc_hw_audio_set_filter(dac, (disc_hw_dac_filter)stock_filter);
    if (stock_dre >= 0) disc_hw_audio_set_dre(dac, stock_dre);
    disc_hw_audio_set_attenuation(dac, attenuation(vol), attenuation(vol));
    /* ~500 ms de búfer (25 periodos de 20 ms): aguanta pausas de la interfaz sin quedarse sin audio.
     * El controlador tiene un tope en bytes: a 192 kHz y más no cabe, así que se prueba con menos periodos. */
    static const unsigned int counts[] = { 25, 16, 12, 8, 6, 4 };
    for (unsigned int i = 0; i < sizeof counts / sizeof *counts; i++) {
        struct pcm_config cfg = {
            .channels = 2, .rate = rate, .period_size = rate / 50, .period_count = counts[i],
            .format = PCM_FORMAT_S32_LE, .start_threshold = (rate / 50) * 4,
        };
        pcm = pcm_open(DISC_HW_PCM_CARD, DISC_HW_PCM_DEVICE, PCM_OUT, &cfg);
        if (pcm && pcm_is_ready(pcm)) {
            if (i) printf("pcm %u Hz: búfer de %u ms\n", rate, counts[i] * 20);
            break;
        }
        fprintf(stderr, "pcm %u Hz, %u periodos: %s\n", rate, counts[i], pcm ? pcm_get_error(pcm) : "?");
        close_pcm();
    }
    if (!pcm) return -1;
    pcm_rate = rate;
    disc_hw_audio_set_mute(dac, 0);
    return 0;
}

/* Escribe al PCM; si falla, lo cierra y lo reabre (hasta 3 intentos). */
static int write_pcm(const int32_t *buf, unsigned int nfr, unsigned int rate, int vol)
{
    static int32_t scaled[4096 * 2];
    for (int attempt = 0; attempt < 3; attempt++) {
        if (!output_is_open() && output_for_rate(rate, vol) != 0) { usleep(100000); continue; }
        if (bt_pcm) {
            int32_t g = bt_gain_q16(vol);
            unsigned int n = nfr * 2 > sizeof scaled / sizeof scaled[0] ? sizeof scaled / sizeof scaled[0] / 2 : nfr;
            for (unsigned int i = 0; i < n * 2; i++) scaled[i] = (int32_t)(((int64_t)buf[i] * g) >> 16);
            long w = alsa.writei(bt_pcm, scaled, n);
            if (w < 0) w = alsa.recover(bt_pcm, (int)w, 1);
            if (w >= 0) return 0;
            fprintf(stderr, "bluetooth write %ld: se reabre\n", w);
            close_pcm();
            continue;
        }
        int r = pcm_writei(pcm, buf, nfr);
        if (r >= 0) return 0;
        fprintf(stderr, "pcm write %d (%s): se reabre la salida\n", r, pcm_get_error(pcm));
        close_pcm();
    }
    pthread_mutex_lock(&mu);
    if (bt_addr[0]) {                                      /* el Bluetooth no responde: volver al cable */
        fprintf(stderr, "Bluetooth sin respuesta: el audio vuelve al cable\n");
        bt_addr[0] = 0;
        info.volume = vol_wired; vol_dirty = 1;
    }
    pthread_mutex_unlock(&mu);
    return -1;
}

/* El decodificador de FiiO espera la posición en milisegundos (con segundos volvía al inicio). */
static void seek_ms(int h, int ms)
{
    if (!dec.seek) return;
    int r = dec.seek(h, (double)ms);
    printf("seek %d ms -> %d\n", ms, r);
}
static void seek_to(int h, int s) { seek_ms(h, s * 1000); }

static uint32_t mono_ms(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

/* Reproduce la pista actual. Devuelve 1 si terminó sola, 0 si hubo un salto/salida, -1 si falló. */
static int play_current(void)
{
    char path[1600];
    int album, track, seek;
    pthread_mutex_lock(&mu);
    album = info.album; track = info.track; seek = req_seek; req_seek = -1;
    int n; const track_t *t = lib_tracks(album, &n);
    album_t *a = lib_get(album);
    if (!a || track < 0 || track >= n) { pthread_mutex_unlock(&mu); return -1; }
    snprintf(path, sizeof path, "%s/%s/%s", music, a->folder, t[track].file);
    info.pos = seek > 0 ? seek : 0;
    info.pos_ms = info.pos * 1000;
    int vol = info.volume;
    pthread_mutex_unlock(&mu);

    /* Como el ejemplo oficial: el decodificador se inicia y se cierra en cada pista.
     * Si se reutiliza, arrastra estado de la pista anterior (p. ej. la posición). */
    dec.init();
    struct MediaInfo *mi = NULL;
    int ok = dec.info(path, &mi);
    unsigned int rate = ok > 0 && mi ? (unsigned int)mi->sampleRate : 0;
    int ch = ok > 0 && mi ? mi->channels : 0;
    free_info(mi);
    if (!rate || (ch != 1 && ch != 2)) { fprintf(stderr, "no se pudo leer %s (info=%d)\n", path, ok); dec.shutdown(); return -1; }
    int h = dec.open(path, NULL, NULL, 0);
    if (h < 0) { dec.shutdown(); return -1; }
    printf("pista: %s (%u Hz, %d canales)\n", path, rate, ch);
    if (output_for_rate(rate, vol) != 0) { fprintf(stderr, "sin salida de audio a %u Hz\n", rate); dec.close(h); dec.shutdown(); return -1; }
    disc_hw_audio_set_mute(dac, 0);                            /* por si quedó silenciado tras una pausa */
    if (seek > 0) seek_to(h, seek);
    eq_reset();

    static int32_t buf[BLOCK_FRAMES * 2];
    uint64_t frames = (uint64_t)(seek > 0 ? seek : 0) * rate;
    int empty = 0, result = 1, fails = 0;
    /* vigilancia: el audio no puede avanzar más rápido que el reloj (si pasa, la salida está rota) */
    uint32_t guard_t0 = mono_ms(); uint64_t guard_f0 = frames;
    for (;;) {
        pthread_mutex_lock(&mu);
        if (quit || req_track >= 0) {
            pthread_mutex_unlock(&mu);
            flush_output();                                    /* descartar lo que quedaba en el búfer */
            result = 0; break;
        }
        if (req_seek >= 0) {                                   /* adelantar/atrasar */
            int s = req_seek; req_seek = -1; info.pos = s; info.pos_ms = s * 1000;
            pthread_mutex_unlock(&mu);
            flush_output();
            seek_to(h, s);
            eq_reset();
            frames = (uint64_t)s * rate;
            guard_t0 = mono_ms(); guard_f0 = frames;
            continue;
        }
        if (route_dirty) {                                     /* se eligió otra salida: reabrir */
            route_dirty = 0;
            pthread_mutex_unlock(&mu);
            close_pcm();
            continue;
        }
        if (vol_dirty) {
            vol_dirty = 0;
            unsigned int at = attenuation(info.volume);
            disc_hw_audio_set_attenuation(dac, at, at);
        }
        if (info.state == PL_PAUSED) {                         /* pausa sin chasquidos */
            disc_hw_audio_set_mute(dac, 1);
            close_pcm();                                       /* al reanudar se abre de nuevo */
            while (info.state == PL_PAUSED && !quit && req_track < 0 && req_seek < 0) pthread_cond_wait(&cv, &mu);
            pthread_mutex_unlock(&mu);
            guard_t0 = mono_ms(); guard_f0 = frames;
            continue;
        }
        pthread_mutex_unlock(&mu);

        int bytes = dec.read(h, (char *)buf, BLOCK_FRAMES * 4 * ch);   /* mono: deja sitio para duplicar */
        if (bytes == 0 && ++empty <= 40) { usleep(5000); continue; }
        if (bytes <= 0) break;                                 /* fin de la pista */
        empty = 0;
        unsigned int nfr = (unsigned int)bytes / (4 * ch);
        if (ch == 1) {                                         /* mono → estéreo */
            for (int i = (int)nfr * 2 - 1; i >= 0; i--) buf[i] = buf[i / 2];
        }
        eq_process(buf, nfr, rate);                            /* ecualizador del Disc (si hay uno activo) */
        if (write_pcm(buf, nfr, rate, info.volume) != 0) {
            if (++fails >= 5) { fprintf(stderr, "salida de audio rota: se detiene\n"); result = -1; break; }
            usleep(200000);
            continue;
        }
        fails = 0;
        frames += nfr;
        uint32_t el = mono_ms() - guard_t0;
        if (el > 500) {
            uint64_t sent_ms = (frames - guard_f0) * 1000 / rate;
            /* el búfer permite adelantarse ~500 ms; más que eso es una salida desbocada */
            if (sent_ms > el + 700) {
                int back_ms = (int)(guard_f0 * 1000 / rate) + (int)el;   /* donde debería ir de verdad */
                fprintf(stderr, "el audio avanza más rápido que el reloj (%llu ms en %u ms): se reinicia la salida y vuelve a %d ms\n",
                        (unsigned long long)sent_ms, el, back_ms);
                close_pcm();
                seek_ms(h, back_ms);
                frames = (uint64_t)back_ms * rate / 1000;
            }
            guard_t0 = mono_ms(); guard_f0 = frames;
        }
        pthread_mutex_lock(&mu);
        info.pos = (int)(frames / rate);
        info.pos_ms = (int)(frames * 1000 / rate);
        pthread_mutex_unlock(&mu);
    }
    dec.close(h);
    dec.shutdown();
    return result;
}

static int track_duration(int album, int track)
{
    int n; const track_t *t = lib_tracks(album, &n);
    int m = 0, s = 0;
    if (t && track >= 0 && track < n) sscanf(t[track].duration, "%d:%d", &m, &s);
    return m * 60 + s;
}

static void *worker(void *arg)
{
    (void)arg;
    struct sched_param sp = { .sched_priority = 20 };          /* que la interfaz no le robe tiempo al audio */
    int pr = pthread_setschedparam(pthread_self(), SCHED_RR, &sp);
    printf("prioridad de audio: %s\n", pr == 0 ? "tiempo real" : "normal");
    /* solo lectura: cómo tiene configurado el usuario el reproductor original (filtro, ganancia, volumen…) */
    FILE *q = popen("sqlite3 -readonly -header /usr/data/fiio/db/sysconfig.db 'SELECT * FROM SYSCONFIG LIMIT 1' 2>&1", "r");
    if (q) {
        char line[2048];
        printf("config del reproductor original:\n");
        while (fgets(line, sizeof line, q)) printf("  %s", line);
        pclose(q);
    }
    read_stock_config();
    int have_dec = load_decoder() == 0, consecutive_errors = 0;
    printf("decodificador FiiO: %s\n", have_dec ? "ok" : "NO disponible");
    pthread_mutex_lock(&mu);
    while (!quit) {
        if (req_track >= 0) { info.track = req_track; req_track = -1; info.state = PL_PLAYING; info.error = 0; }
        if (info.state == PL_STOPPED || info.track < 0) { pthread_cond_wait(&cv, &mu); continue; }
        pthread_mutex_unlock(&mu);
        int r = have_dec ? play_current() : -1;
        pthread_mutex_lock(&mu);
        if (r == 0) continue;                                  /* salto o salida */
        if (r < 0) {
            info.error = 1;
            if (++consecutive_errors >= 3) {                   /* no recorrer el álbum en silencio */
                fprintf(stderr, "3 pistas seguidas fallaron: se detiene\n");
                info.state = PL_STOPPED; consecutive_errors = 0;
                continue;
            }
        } else consecutive_errors = 0;
        int nx = r > 0 && info.repeat == REPEAT_ONE ? info.track : queue_after(info.track);
        if (nx < 0 && info.repeat == REPEAT_ALL) nx = queue_restart(info.ntracks, info.shuffle);   /* otra vuelta al álbum */
        if (nx >= 0) {                                         /* siguiente pista de la cola */
            info.track = nx; info.pos = 0;
            info.dur = track_duration(info.album, info.track);
        } else {                                               /* fin del álbum */
            info.state = PL_STOPPED; info.pos = 0;
            pthread_mutex_unlock(&mu);
            close_pcm();
            pthread_mutex_lock(&mu);
        }
    }
    pthread_mutex_unlock(&mu);
    close_pcm();
    if (dac) { disc_hw_audio_close(dac); dac = NULL; }
    return NULL;
}

void player_init(const char *music_root, const char *settings_path)
{
    snprintf(music, sizeof music, "%s", music_root);
    snprintf(settings, sizeof settings, "%s", settings_path);
    load_settings();
    pthread_create(&thread, NULL, worker, NULL);
}

void player_play_album(int album, int track)
{
    int n; lib_tracks(album, &n);
    pthread_mutex_lock(&mu);
    if (track < 0) track = info.shuffle ? queue_random_start(n) : 0;
    queue_build(n, track, info.shuffle);
    info.album = album; info.ntracks = n;
    req_track = track; info.track = track; info.pos = 0; info.dur = track_duration(album, track);
    info.state = PL_PLAYING;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

void player_toggle(void)
{
    pthread_mutex_lock(&mu);
    if (info.state == PL_PLAYING) info.state = PL_PAUSED;
    else if (info.state == PL_PAUSED) info.state = PL_PLAYING;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
}

static void jump(int track)
{
    pthread_mutex_lock(&mu);
    if (info.album >= 0 && track >= 0 && track < info.ntracks) {
        req_track = track; info.track = track; info.pos = 0;
        info.dur = track_duration(info.album, track);
        info.state = PL_PLAYING;
        pthread_cond_broadcast(&cv);
    }
    pthread_mutex_unlock(&mu);
}

void player_next(void)
{
    pthread_mutex_lock(&mu);
    int nx = info.album >= 0 ? queue_after(info.track) : -1;
    if (nx < 0 && info.album >= 0 && info.repeat == REPEAT_ALL) nx = queue_restart(info.ntracks, info.shuffle);
    pthread_mutex_unlock(&mu);
    if (nx >= 0) jump(nx);
}

void player_prev(void)
{
    pthread_mutex_lock(&mu);
    int album = info.album, pos = info.pos, pv = queue_before(info.track);
    pthread_mutex_unlock(&mu);
    if (album < 0) return;
    if (pos > 3 || pv < 0) player_seek(0); else jump(pv);
}

void player_set_repeat(int mode)
{
    if (mode < REPEAT_OFF || mode > REPEAT_ONE) mode = REPEAT_OFF;
    pthread_mutex_lock(&mu);
    int changed = mode != info.repeat;
    info.repeat = mode;
    pthread_mutex_unlock(&mu);
    if (changed) { printf("repetir: %d\n", mode); save_settings(); }
}

void player_set_shuffle(int on)
{
    pthread_mutex_lock(&mu);
    on = on != 0;
    int changed = on != info.shuffle;
    info.shuffle = on;
    if (changed && info.album >= 0) queue_build(info.ntracks, info.track, on);   /* la actual sigue; el resto se reordena */
    pthread_mutex_unlock(&mu);
    if (changed) { printf("shuffle: %s\n", on ? "sí" : "no"); save_settings(); }
}

void player_seek(int s)
{
    pthread_mutex_lock(&mu);
    if (info.state != PL_STOPPED) { req_seek = s < 0 ? 0 : s; info.pos = req_seek; pthread_cond_broadcast(&cv); }
    pthread_mutex_unlock(&mu);
}

void player_set_volume(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    pthread_mutex_lock(&mu);
    info.volume = v; vol_dirty = 1;
    if (bt_addr[0]) vol_bt = v; else vol_wired = v;
    pthread_mutex_unlock(&mu);
    save_settings();
}

void player_get(player_info *out)
{
    pthread_mutex_lock(&mu);
    *out = info;
    pthread_mutex_unlock(&mu);
}

void player_shutdown(void)
{
    pthread_mutex_lock(&mu);
    quit = 1;
    pthread_cond_broadcast(&cv);
    pthread_mutex_unlock(&mu);
    pthread_join(thread, NULL);
}
