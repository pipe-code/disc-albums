/* Pausa al desconectar, como un reproductor normal:
 *  - se sacan los audífonos / el cable auxiliar del jack, o
 *  - se corta la corriente USB (p. ej. se apaga el carro con el Disc conectado al cargador).
 * Solo con la salida por cable y mientras suena. El corte de corriente se puede desactivar con
 * "pause_on_power_loss=0" en cache/settings.txt.
 *
 * El SDK de FiiO no trae una función para el jack, así que al arrancar se buscan las fuentes habituales de
 * Linux y se anotan en log.txt (con "diag=1" en settings.txt, además, todo lo que cambie en el sistema): interruptores de entrada (SW_HEADPHONE_INSERT…), /sys/class/switch,
 * /sys/class/extcon, controles "Jack" del mezclador ALSA y /sys/class/power_supply. */
#include "app.h"
#include "player.h"
#include "mixer.h"
#include "disc_hw.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#define MAX_SRC 8
#define JACK_BITS ((1u << SW_HEADPHONE_INSERT) | (1u << SW_LINEOUT_INSERT) | (1u << SW_JACK_PHYSICAL_INSERT))

typedef enum { SRC_INPUT, SRC_FILE, SRC_EXTCON, SRC_MIXER } src_kind;
typedef struct { src_kind kind; int fd; char path[320]; struct mixer_ctl *ctl; int last; } source;

static source jack[MAX_SRC], power[MAX_SRC];
static int njack, npower, pause_on_power = 1, diag_on;
static struct mixer *mixer;

static uint32_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static int read_file(const char *path, char *buf, size_t n)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    size_t r = fread(buf, 1, n - 1, f);
    fclose(f);
    buf[r] = 0;
    while (r && (buf[r - 1] == '\n' || buf[r - 1] == ' ')) buf[--r] = 0;
    return 0;
}

static int looks_like_jack(const char *name)
{
    static const char *keys[] = { "h2w", "headphone", "headset", "jack", "hp", "lineout", "line-out", "earphone" };
    for (unsigned i = 0; i < sizeof keys / sizeof *keys; i++) if (strcasestr(name, keys[i])) return 1;
    return 0;
}

/* estado: 1 = conectado, 0 = desconectado, -1 = no se pudo leer */
static int read_src(source *s)
{
    char buf[512];
    switch (s->kind) {
    case SRC_INPUT: {
        unsigned long sw[(SW_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
        if (ioctl(s->fd, EVIOCGSW(sizeof sw), sw) < 0) return -1;
        return (sw[0] & JACK_BITS) != 0;
    }
    case SRC_FILE:
        if (read_file(s->path, buf, sizeof buf) != 0) return -1;
        return atoi(buf) != 0;
    case SRC_EXTCON: {                                  /* líneas "NOMBRE=0/1": cuenta cualquier conector de audio */
        if (read_file(s->path, buf, sizeof buf) != 0) return -1;
        int in = 0;
        for (char *l = strtok(buf, "\n"); l; l = strtok(NULL, "\n")) {
            char *eq = strchr(l, '=');
            if (eq && looks_like_jack(l) && atoi(eq + 1)) in = 1;
        }
        return in;
    }
    case SRC_MIXER:
        return mixer_ctl_get_value(s->ctl, 0) > 0;
    }
    return -1;
}

static void add(source *arr, int *n, source s, const char *what)
{
    if (*n >= MAX_SRC) return;
    s.last = read_src(&s);
    arr[(*n)++] = s;
    printf("desconexión: vigilando %s %s (ahora %d)\n", what, s.path, s.last);
}

static void scan_inputs(void)
{
    for (int i = 0; i < 32; i++) {
        char path[64], name[96] = "";
        snprintf(path, sizeof path, "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        unsigned long ev = 0, sw[(SW_MAX + 8 * sizeof(long)) / (8 * sizeof(long))] = {0};
        ioctl(fd, EVIOCGBIT(0, sizeof ev), &ev);
        if (ev & (1ul << EV_SW)) ioctl(fd, EVIOCGBIT(EV_SW, sizeof sw), sw);
        printf("entrada %s \"%s\": eventos 0x%lx, interruptores 0x%lx\n", path, name, ev, sw[0]);
        if (sw[0] & JACK_BITS) {
            source s = { .kind = SRC_INPUT, .fd = fd };
            snprintf(s.path, sizeof s.path, "%s (%s)", path, name);
            add(jack, &njack, s, "jack");
        } else close(fd);
    }
}

static void scan_dir(const char *base, src_kind kind, const char *file)
{
    DIR *d = opendir(base);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[320], name[96] = "", val[256] = "";
        snprintf(p, sizeof p, "%s/%s/name", base, e->d_name);
        read_file(p, name, sizeof name);
        snprintf(p, sizeof p, "%s/%s/%s", base, e->d_name, file);
        read_file(p, val, sizeof val);
        for (char *c = val; *c; c++) if (*c == '\n') *c = ' ';
        printf("%s/%s (%s): %s\n", base, e->d_name, name, val);
        if (looks_like_jack(e->d_name) || looks_like_jack(name) || (kind == SRC_EXTCON && looks_like_jack(val))) {
            source s = { .kind = kind, .fd = -1 };
            snprintf(s.path, sizeof s.path, "%s", p);
            add(jack, &njack, s, "jack");
        }
    }
    closedir(d);
}

static void scan_mixer(void)
{
    mixer = mixer_open(0);
    if (!mixer) { printf("mezclador ALSA: no se pudo abrir\n"); return; }
    unsigned int n = mixer_get_num_ctls(mixer);
    printf("mezclador ALSA: %u controles\n", n);
    for (unsigned int i = 0; i < n; i++) {
        struct mixer_ctl *c = mixer_get_ctl(mixer, i);
        const char *name = c ? mixer_ctl_get_name(c) : NULL;
        if (!name || !strcasestr(name, "jack")) continue;
        printf("  control \"%s\" = %d\n", name, mixer_ctl_get_value(c, 0));
        source s = { .kind = SRC_MIXER, .fd = -1, .ctl = c };
        snprintf(s.path, sizeof s.path, "mixer:%s", name);
        add(jack, &njack, s, "jack");
    }
}

static void scan_power(void)
{
    const char *base = "/sys/class/power_supply";
    DIR *d = opendir(base);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[320], type[32] = "", online[16] = "", status[32] = "";
        snprintf(p, sizeof p, "%s/%s/type", base, e->d_name);    read_file(p, type, sizeof type);
        snprintf(p, sizeof p, "%s/%s/status", base, e->d_name);  read_file(p, status, sizeof status);
        snprintf(p, sizeof p, "%s/%s/online", base, e->d_name);
        int has_online = read_file(p, online, sizeof online) == 0;
        printf("energía %s: tipo %s, online %s, estado %s\n", e->d_name, type, has_online ? online : "-", status);
        if (has_online && strcasecmp(type, "Battery")) {          /* cargador / USB */
            source s = { .kind = SRC_FILE, .fd = -1 };
            snprintf(s.path, sizeof s.path, "%s", p);
            add(power, &npower, s, "corriente");
        }
    }
    closedir(d);
}


/* ---- diagnóstico (temporal): buscar por dónde avisa el Disc del jack y del USB ----
 * Anota en log.txt, con la hora (t=ms), cualquier cambio en: controles del mezclador ALSA, contadores de
 * /proc/interrupts, archivos de /sys con nombres de detección, y la corriente de la batería. */
#define DIAG_MAX_LINES 500
#define MAX_WATCH 300
static int diag_lines;
static struct { char path[256]; char val[64]; } watch[MAX_WATCH];
static int nwatch;
static int *mix_val; static unsigned int mix_n;
static struct { int irq; unsigned long long cnt; int logged; char name[80]; } irqs[160];
static int nirq;
static int bat_sign = 2;

#define DLOG(...) do { if (diag_lines < DIAG_MAX_LINES) { diag_lines++; printf("diag t=%u ", now_ms()); printf(__VA_ARGS__); } } while (0)

static int mix_get(unsigned int i)
{
    struct mixer_ctl *c = mixer_get_ctl(mixer, i);
    if (!c) return 0;
    int v = 0, n = (int)mixer_ctl_get_num_values(c);
    for (int k = 0; k < n && k < 4; k++) v = v * 131 + mixer_ctl_get_value(c, (unsigned int)k);
    return v;
}

static int read_irqs(int log_changes)
{
    FILE *f = fopen("/proc/interrupts", "r");
    if (!f) return 0;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        int irq; unsigned long long cnt; char rest[200] = "";
        if (sscanf(line, " %d: %llu %199[^\n]", &irq, &cnt, rest) < 2) continue;
        int j = 0;
        while (j < nirq && irqs[j].irq != irq) j++;
        if (j == nirq) {
            if (nirq >= 160) continue;
            irqs[nirq].irq = irq; irqs[nirq].cnt = cnt; irqs[nirq].logged = 0;
            snprintf(irqs[nirq].name, sizeof irqs[nirq].name, "%.79s", rest);
            nirq++;
            continue;
        }
        if (cnt != irqs[j].cnt && log_changes && irqs[j].logged < 12) {
            irqs[j].logged++;
            DLOG("irq %d (+%llu) %s\n", irq, cnt - irqs[j].cnt, irqs[j].name);
        }
        irqs[j].cnt = cnt;
    }
    fclose(f);
    return 1;
}

static int detect_name(const char *n)
{
    static const char *k[] = { "det", "jack", "headphone", "hp_", "_hp", "vbus", "plug", "online", "present",
                               "usb_", "charg", "earphone", "lineout", "insert" };
    for (unsigned i = 0; i < sizeof k / sizeof *k; i++) if (strcasestr(n, k[i])) return 1;
    return 0;
}

static void walk(const char *dir, int depth)
{
    if (depth > 6 || nwatch >= MAX_WATCH) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) && nwatch < MAX_WATCH) {
        if (e->d_name[0] == '.' || !strcmp(e->d_name, "subsystem") || !strcmp(e->d_name, "driver") ||
            !strcmp(e->d_name, "power") || !strcmp(e->d_name, "firmware_node")) continue;
        char p[256];
        snprintf(p, sizeof p, "%.190s/%.60s", dir, e->d_name);
        if (e->d_type == DT_DIR) { walk(p, depth + 1); continue; }
        if (e->d_type != DT_REG || !detect_name(e->d_name)) continue;
        char v[64] = "";
        if (read_file(p, v, sizeof v) != 0) continue;
        snprintf(watch[nwatch].path, sizeof watch[nwatch].path, "%s", p);
        snprintf(watch[nwatch].val, sizeof watch[nwatch].val, "%s", v);
        nwatch++;
        printf("diag sys %s = %s\n", p, v);
    }
    closedir(d);
}

static void list_dir(const char *dir);
static void list_dir_cls(const char *cls) { char p[96]; snprintf(p, sizeof p, "/sys/class/%s", cls); list_dir(p); }

static void list_dir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) { printf("diag %s: no existe\n", dir); return; }
    char buf[600] = ""; struct dirent *e;
    while ((e = readdir(d))) if (e->d_name[0] != '.' && strlen(buf) + strlen(e->d_name) < sizeof buf - 2) { strcat(buf, e->d_name); strcat(buf, " "); }
    closedir(d);
    printf("diag %s: %s\n", dir, buf);
}

/* todos los atributos de los dispositivos de una clase (el DAC cs43131, el cargador sgm41513, el USB-C aw35615…):
 * se anotan y se vigilan, por si alguno cambia al conectar o sacar los audífonos */
static void watch_class(const char *cls)
{
    char base[96]; snprintf(base, sizeof base, "/sys/class/%s", cls);
    DIR *d = opendir(base);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char dev[200]; snprintf(dev, sizeof dev, "%s/%.60s", base, e->d_name);
        DIR *a = opendir(dev);
        if (!a) continue;
        struct dirent *f;
        while ((f = readdir(a)) && nwatch < MAX_WATCH) {
            if (f->d_name[0] == '.' || !strcmp(f->d_name, "uevent") || f->d_type == DT_DIR || f->d_type == DT_LNK) continue;
            char p[256], v[64] = "";
            snprintf(p, sizeof p, "%.190s/%.60s", dev, f->d_name);
            if (read_file(p, v, sizeof v) != 0) { printf("diag sys %s (no se puede leer)\n", p); continue; }
            for (char *c = v; *c; c++) if (*c == '\n') *c = ' ';
            snprintf(watch[nwatch].path, sizeof watch[nwatch].path, "%s", p);
            snprintf(watch[nwatch].val, sizeof watch[nwatch].val, "%s", v);
            nwatch++;
            printf("diag sys %s = %s\n", p, v);
        }
        closedir(a);
    }
    closedir(d);
}

/* tarjetas de sonido además de la 0: nombres de sus controles (por si una tiene "Headphone Jack") */
static void list_cards(void)
{
    char buf[512] = "";
    read_file("/proc/asound/cards", buf, sizeof buf);
    printf("diag tarjetas de sonido:\n%s\n", buf);
    for (int card = 1; card < 4; card++) {
        struct mixer *mx = mixer_open(card);
        if (!mx) continue;
        unsigned int n = mixer_get_num_ctls(mx);
        for (unsigned int i = 0; i < n; i++) {
            struct mixer_ctl *c = mixer_get_ctl(mx, i);
            if (c) printf("diag tarjeta %d control \"%s\" = %d\n", card, mixer_ctl_get_name(c), mixer_ctl_get_value(c, 0));
        }
        mixer_close(mx);
    }
}

static void diag_init(void)
{
    static const char *cls[] = { "cs43131", "cs43131c", "sgm41513", "aw35615", "usb_role", "android_usb", "misc" };
    for (unsigned i = 0; i < sizeof cls / sizeof *cls; i++) { list_dir_cls(cls[i]); if (i < 5) watch_class(cls[i]); }
    list_cards();
    list_dir("/sys/class");
    list_dir("/sys/class/udc");
    list_dir("/sys/class/typec");
    list_dir("/sys/class/gpio");
    if (mixer) {
        mix_n = mixer_get_num_ctls(mixer);
        mix_val = calloc(mix_n ? mix_n : 1, sizeof *mix_val);
        for (unsigned int i = 0; i < mix_n; i++) {
            struct mixer_ctl *c = mixer_get_ctl(mixer, i);
            mix_val[i] = mix_get(i);
            printf("diag mezclador %u \"%s\" = %d (%u valores)\n", i, c ? mixer_ctl_get_name(c) : "?",
                   c ? mixer_ctl_get_value(c, 0) : 0, c ? mixer_ctl_get_num_values(c) : 0);
        }
    }
    walk("/sys/devices/platform", 0);
    walk("/sys/class/power_supply/cw221X-bat", 0);
    read_irqs(0);
    printf("diag: %d archivos vigilados, %d interrupciones, %u controles\n", nwatch, nirq, mix_n);
}

static void diag_poll(void)
{
    static uint32_t last;
    uint32_t t = now_ms();
    if (t - last < 1000 || diag_lines >= DIAG_MAX_LINES) return;
    last = t;
    for (unsigned int i = 0; i < mix_n; i++) {
        int v = mix_get(i);
        if (v != mix_val[i]) {
            struct mixer_ctl *c = mixer_get_ctl(mixer, i);
            DLOG("mezclador \"%s\": %d -> %d\n", c ? mixer_ctl_get_name(c) : "?", mix_val[i], v);
            mix_val[i] = v;
        }
    }
    for (int i = 0; i < nwatch; i++) {
        char v[64] = "";
        if (read_file(watch[i].path, v, sizeof v) != 0 || !strcmp(v, watch[i].val)) continue;
        DLOG("sys %s: %s -> %s\n", watch[i].path, watch[i].val, v);
        snprintf(watch[i].val, sizeof watch[i].val, "%s", v);
    }
    read_irqs(1);
    int cur;
    if (disc_hw_battery_current_raw(&cur) == 0) {
        int sg = cur > 20000 ? 1 : cur < -20000 ? -1 : 0;     /* µA: cargando / descargando / ~0 */
        if (sg != bat_sign) { DLOG("batería: corriente %d (%s)\n", cur, sg > 0 ? "cargando" : sg < 0 ? "descargando" : "~0"); bat_sign = sg; }
    }
}

void unplug_init(const char *settings_path)
{
    FILE *f = fopen(settings_path, "r");
    char line[128]; int v;
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "pause_on_power_loss=%d", &v) == 1) pause_on_power = v != 0;
        else if (sscanf(line, "diag=%d", &v) == 1) diag_on = v != 0;
    if (f) fclose(f);

    scan_inputs();
    scan_dir("/sys/class/switch", SRC_FILE, "state");
    scan_dir("/sys/class/extcon", SRC_EXTCON, "state");
    scan_mixer();
    scan_power();
    printf("desconexión: %d fuente(s) de jack, %d de corriente (pausar sin corriente: %s)\n",
           njack, npower, pause_on_power ? "sí" : "no");
    if (diag_on) diag_init();          /* solo con "diag=1" en settings.txt */
}

/* se llama en cada vuelta del bucle principal; revisa cada 300 ms */
void unplug_poll(void)
{
    static uint32_t last;
    uint32_t t = now_ms();
    if (t - last < 300) return;
    last = t;
    if (diag_on) diag_poll();

    int jack_out = 0, power_out = 0;
    for (int i = 0; i < njack; i++) {
        int s = read_src(&jack[i]);
        if (s < 0) continue;
        if (s != jack[i].last) printf("jack %s: %d -> %d\n", jack[i].path, jack[i].last, s);
        if (jack[i].last == 1 && s == 0) jack_out = 1;
        jack[i].last = s;
    }
    for (int i = 0; i < npower; i++) {
        int s = read_src(&power[i]);
        if (s < 0) continue;
        if (s != power[i].last) printf("corriente %s: %d -> %d\n", power[i].path, power[i].last, s);
        if (power[i].last == 1 && s == 0) power_out = 1;
        power[i].last = s;
    }
    if (!jack_out && !(power_out && pause_on_power)) return;

    player_info pi; player_get(&pi);
    if (pi.state != PL_PLAYING || player_output_is_bt()) return;
    printf("pausa: %s\n", jack_out ? "se desconectó el cable de audio" : "se cortó la corriente USB");
    player_toggle();
}
