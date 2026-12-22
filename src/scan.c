/* Escáner de la biblioteca: recorre la carpeta de música, lee las etiquetas y la portada incrustada
 * de cada FLAC (sin librerías externas: solo los bloques de metadatos del inicio del archivo)
 * y deja una caché lista para la interfaz:
 *   cache/albums.tsv            id, álbum, artista, año, carpeta, n.º de pistas, firma, tipo (P/A), género (ordenado alfabéticamente)
 *   cache/tracks/<id>.tsv       disco, pista, título, duración, archivo
 *   cache/covers/<id>.bin       portada 168×168 (formato .bin de LVGL 8, 32 bits)
 *   cache/covers/<id>_sNN.bin   la misma portada aplastada a lo ancho (84, 42 y 21 px)
 * Los álbumes cuya carpeta no cambió (misma fecha y número de archivos) se reutilizan tal cual. */
#include "scan.h"
#include "app.h"
#include "extra/libs/sjpg/tjpgd.h"
#include "extra/libs/png/lodepng.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#define MAX_ALBUMS 4096
#define CACHE_VERSION "4"     /* subirlo obliga a releer todo (p. ej. tras corregir el lector de etiquetas) */
#define MAX_TRACKS 512

typedef struct {
    char *folder;          /* relativa a la raíz de música */
    char id[9];
    char sig[40];
    char *album, *artist, *year, *genre;
    int ntracks;
    char *sortkey;
    int reused;
    int playlist;          /* 1 = playlist (.m3u8): sus pistas están en otras carpetas */
    char *plfile;          /* ruta del .m3u8 relativa a la raíz de música */
} scan_album;

static scan_album *albums;
static int nalbums;
static const char *music_root, *cache_root;

/* ---------- utilidades ---------- */

static char *xstrdup(const char *s) { size_t n = strlen(s) + 1; char *d = malloc(n); memcpy(d, s, n); return d; }

static void mkdir_p(const char *path)
{
    char tmp[1024];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++)
        if (*p == '/') { *p = 0; mkdir(tmp, 0755); *p = '/'; }
    mkdir(tmp, 0755);
}

static uint32_t fnv1a(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; }
    return h;
}

static int has_ext(const char *name, const char *ext)
{
    size_t n = strlen(name), e = strlen(ext);
    return n > e && strcasecmp(name + n - e, ext) == 0;
}

/* clave de orden: minúsculas, sin acentos, sin "the/el/la/los/las" al inicio */
static char *make_sortkey(const char *s)
{
    static const char map[65] = /* U+00C0..U+00FF → letra base */
        "aaaaaaaceeeeiiiidnooooo/ouuuuyts" "aaaaaaaceeeeiiiidnooooo/ouuuuyty";
    char *out = malloc(strlen(s) + 1), *o = out;
    const unsigned char *p = (const unsigned char *)s;
    while (*p == ' ' || *p == '"' || *p == '\'' || *p == '(' || *p == '_') p++;
    const char *arts[] = { "the ", "el ", "la ", "los ", "las " };
    for (int i = 0; i < 5; i++)
        if (strncasecmp((const char *)p, arts[i], strlen(arts[i])) == 0) { p += strlen(arts[i]); break; }
    while (*p) {
        if (*p == 0xC3 && p[1] >= 0x80 && p[1] <= 0xBF) { *o++ = map[p[1] - 0x80]; p += 2; }
        else if (*p < 0x80) { *o++ = (char)((*p >= 'A' && *p <= 'Z') ? *p + 32 : *p); p++; }
        else p++;
    }
    *o = 0;
    return out;
}

/* ---------- lectura de metadatos FLAC ---------- */

typedef struct {
    char title[256], artist[256], albumartist[256], album[256], date[32], genre[64];
    int track, disc;
    uint32_t seconds;
    uint8_t *pic; uint32_t pic_len; int pic_type;
} flac_info;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]; }

static void set_field(char *dst, size_t cap, const char *v, size_t n)
{
    if (dst[0]) return;                       /* el primer valor gana (ARTIST multivalor) */
    if (n >= cap) n = cap - 1;
    memcpy(dst, v, n); dst[n] = 0;
    for (char *c = dst; *c; c++) if (*c == '\t' || *c == '\n' || *c == '\r') *c = ' ';
}

static void parse_comments(flac_info *fi, const uint8_t *b, uint32_t len)
{
    if (len < 8) return;
    uint32_t vl = le32(b), off = 4 + vl;
    if (off + 4 > len) return;
    uint32_t n = le32(b + off); off += 4;
    for (uint32_t i = 0; i < n && off + 4 <= len; i++) {
        uint32_t cl = le32(b + off); off += 4;
        if (off + cl > len) break;
        const char *c = (const char *)b + off, *eq = memchr(c, '=', cl);
        if (eq) {
            size_t kl = eq - c, vlen = cl - kl - 1;
            const char *v = eq + 1;
#define K(name) (kl == sizeof(name) - 1 && strncasecmp(c, name, kl) == 0)
            if (K("TITLE")) set_field(fi->title, sizeof fi->title, v, vlen);
            else if (K("ARTIST")) set_field(fi->artist, sizeof fi->artist, v, vlen);
            else if (K("ALBUMARTIST") || K("ALBUM ARTIST")) set_field(fi->albumartist, sizeof fi->albumartist, v, vlen);
            else if (K("ALBUM")) set_field(fi->album, sizeof fi->album, v, vlen);
            else if (K("GENRE")) set_field(fi->genre, sizeof fi->genre, v, vlen);
            else if (K("DATE") || K("YEAR")) set_field(fi->date, sizeof fi->date, v, vlen);
            else if ((K("TRACKNUMBER") && !fi->track) || (K("DISCNUMBER") && !fi->disc)) {
                /* el valor no termina en 0: copiarlo acotado antes de convertir
                 * (si no, los bytes de la etiqueta siguiente se leían como dígitos: "1" → "13") */
                char num[16];
                size_t m = vlen < sizeof num - 1 ? vlen : sizeof num - 1;
                memcpy(num, v, m); num[m] = 0;
                if (K("TRACKNUMBER")) fi->track = atoi(num); else fi->disc = atoi(num);
            }
#undef K
        }
        off += cl;
    }
}

/* want_pic: 1 = guardar la portada (se lee solo para el primer archivo que la tenga) */
static int read_flac(const char *path, flac_info *fi, int want_pic)
{
    memset(fi, 0, sizeof *fi);
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t h[10];
    if (fread(h, 1, 4, f) != 4) { fclose(f); return -1; }
    if (memcmp(h, "ID3", 3) == 0) {           /* etiqueta ID3v2 delante (raro, pero existe) */
        if (fread(h + 4, 1, 6, f) != 6) { fclose(f); return -1; }
        long sz = (h[6] & 0x7f) << 21 | (h[7] & 0x7f) << 14 | (h[8] & 0x7f) << 7 | (h[9] & 0x7f);
        fseek(f, 10 + sz, SEEK_SET);
        if (fread(h, 1, 4, f) != 4) { fclose(f); return -1; }
    }
    if (memcmp(h, "fLaC", 4) != 0) { fclose(f); return -1; }
    int last = 0;
    while (!last) {
        uint8_t bh[4];
        if (fread(bh, 1, 4, f) != 4) break;
        last = bh[0] & 0x80;
        int type = bh[0] & 0x7f;
        uint32_t len = (uint32_t)bh[1] << 16 | bh[2] << 8 | bh[3];
        if (type == 0 && len >= 18) {                         /* STREAMINFO */
            uint8_t s[34];
            if (fread(s, 1, 18, f) != 18) break;
            uint32_t rate = (uint32_t)s[10] << 12 | s[11] << 4 | s[12] >> 4;
            uint64_t total = ((uint64_t)(s[13] & 0x0f) << 32) | be32(s + 14);
            if (rate) fi->seconds = (uint32_t)(total / rate);
            fseek(f, len - 18, SEEK_CUR);
        } else if (type == 4 && len < (1u << 20)) {           /* VORBIS_COMMENT */
            uint8_t *b = malloc(len);
            if (fread(b, 1, len, f) == len) parse_comments(fi, b, len);
            free(b);
        } else if (type == 6 && want_pic && (!fi->pic || fi->pic_type != 3) && len < (8u << 20)) { /* PICTURE */
            uint8_t *b = malloc(len);
            if (fread(b, 1, len, f) != len) { free(b); break; }
            uint32_t ptype = be32(b), o = 4, ml = be32(b + o); o += 4 + ml;
            uint32_t dl = be32(b + o); o += 4 + dl + 16;
            uint32_t datalen = be32(b + o); o += 4;
            if (o + datalen <= len) {
                free(fi->pic);
                fi->pic = malloc(datalen);
                memcpy(fi->pic, b + o, datalen);
                fi->pic_len = datalen; fi->pic_type = (int)ptype;
            }
            free(b);
        } else {
            fseek(f, len, SEEK_CUR);
        }
    }
    fclose(f);
    return 0;
}

/* Letra (etiqueta LYRICS o UNSYNCEDLYRICS) de un FLAC; devuelve texto con malloc o NULL. */
char *flac_read_lyrics(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t h[10];
    char *out = NULL;
    if (fread(h, 1, 4, f) != 4) { fclose(f); return NULL; }
    if (memcmp(h, "ID3", 3) == 0) {
        if (fread(h + 4, 1, 6, f) != 6) { fclose(f); return NULL; }
        long sz = (h[6] & 0x7f) << 21 | (h[7] & 0x7f) << 14 | (h[8] & 0x7f) << 7 | (h[9] & 0x7f);
        fseek(f, 10 + sz, SEEK_SET);
        if (fread(h, 1, 4, f) != 4) { fclose(f); return NULL; }
    }
    if (memcmp(h, "fLaC", 4) != 0) { fclose(f); return NULL; }
    int last = 0;
    while (!last && !out) {
        uint8_t bh[4];
        if (fread(bh, 1, 4, f) != 4) break;
        last = bh[0] & 0x80;
        int type = bh[0] & 0x7f;
        uint32_t len = (uint32_t)bh[1] << 16 | bh[2] << 8 | bh[3];
        if (type != 4 || len > (1u << 20)) { fseek(f, len, SEEK_CUR); continue; }
        uint8_t *b = malloc(len);
        if (fread(b, 1, len, f) == len && len >= 8) {
            uint32_t off = 4 + le32(b);
            uint32_t n = off + 4 <= len ? le32(b + off) : 0; off += 4;
            for (uint32_t i = 0; i < n && off + 4 <= len && !out; i++) {
                uint32_t cl = le32(b + off); off += 4;
                if (off + cl > len) break;
                const char *c = (const char *)b + off;
                if (cl > 7 && strncasecmp(c, "LYRICS=", 7) == 0) { out = malloc(cl - 6); memcpy(out, c + 7, cl - 7); out[cl - 7] = 0; }
                else if (cl > 15 && strncasecmp(c, "UNSYNCEDLYRICS=", 15) == 0) { out = malloc(cl - 14); memcpy(out, c + 15, cl - 15); out[cl - 15] = 0; }
                off += cl;
            }
        }
        free(b);
    }
    fclose(f);
    return out;
}

/* ---------- portadas ---------- */

typedef struct { const uint8_t *src; size_t len, pos; uint8_t *rgb; int w, h; } jpg_ctx;

static size_t jpg_in(JDEC *jd, uint8_t *buf, size_t n)
{
    jpg_ctx *c = jd->device;
    if (n > c->len - c->pos) n = c->len - c->pos;
    if (buf) memcpy(buf, c->src + c->pos, n);
    c->pos += n;
    return n;
}

static int jpg_out(JDEC *jd, void *bitmap, JRECT *r)
{
    jpg_ctx *c = jd->device;
    const uint8_t *s = bitmap;
    for (int y = r->top; y <= r->bottom; y++) {
        uint8_t *d = c->rgb + ((size_t)y * c->w + r->left) * 3;
        size_t n = (size_t)(r->right - r->left + 1) * 3;
        memcpy(d, s, n); s += n;
    }
    return 1;
}

/* Devuelve RGB888 (w×h). Escala en el decodificador para no gastar memoria con portadas grandes. */
static uint8_t *decode_image_min(const uint8_t *data, size_t len, int *w, int *h, int want)
{
    if (len > 8 && memcmp(data, "\x89PNG", 4) == 0) {
        unsigned char *rgba; unsigned pw, ph;
        if (lodepng_decode32(&rgba, &pw, &ph, data, len)) return NULL;
        uint8_t *rgb = malloc((size_t)pw * ph * 3);
        for (size_t i = 0; i < (size_t)pw * ph; i++) memcpy(rgb + i * 3, rgba + i * 4, 3);
        lv_mem_free(rgba);
        *w = pw; *h = ph;
        return rgb;
    }
    uint8_t pool[16384];                                   /* local: se usa también desde otro hilo */
    JDEC jd; jpg_ctx c = { data, len, 0, NULL, 0, 0 };
    if (jd_prepare(&jd, jpg_in, pool, sizeof pool, &c) != JDR_OK) return NULL;
    int scale = 0, mn = jd.width < jd.height ? jd.width : jd.height;
    while (scale < 3 && (mn >> (scale + 1)) >= want) scale++;
    c.w = (jd.width + (1 << scale) - 1) >> scale;
    c.h = (jd.height + (1 << scale) - 1) >> scale;
    c.rgb = calloc((size_t)c.w * c.h, 3);
    if (jd_decomp(&jd, jpg_out, scale) != JDR_OK) { free(c.rgb); return NULL; }
    *w = c.w; *h = c.h;
    return c.rgb;
}

static uint8_t *decode_image(const uint8_t *data, size_t len, int *w, int *h)
{
    return decode_image_min(data, len, w, h, COVER_SIZE);
}

/* recorte cuadrado central + promedio por áreas → BGRA de dw×dh */
static void resample(const uint8_t *rgb, int w, int h, uint8_t *out, int dw, int dh)
{
    int side = w < h ? w : h, ox = (w - side) / 2, oy = (h - side) / 2;
    for (int y = 0; y < dh; y++) {
        int y0 = oy + y * side / dh, y1 = oy + (y + 1) * side / dh; if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < dw; x++) {
            int x0 = ox + x * side / dw, x1 = ox + (x + 1) * side / dw; if (x1 <= x0) x1 = x0 + 1;
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++) {
                    const uint8_t *p = rgb + ((size_t)yy * w + xx) * 3;
                    r += p[0]; g += p[1]; b += p[2]; n++;
                }
            uint8_t *d = out + ((size_t)y * dw + x) * 4;
            d[0] = b / n; d[1] = g / n; d[2] = r / n; d[3] = 0xff;
        }
    }
}

static void write_bin(const char *path, const uint8_t *bgra, int w, int h)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    uint32_t hdr = 4u | (uint32_t)w << 10 | (uint32_t)h << 21;   /* LV_IMG_CF_TRUE_COLOR */
    fwrite(&hdr, 4, 1, f);
    fwrite(bgra, 4, (size_t)w * h, f);
    fclose(f);
}

static void placeholder(uint8_t *rgb, int s)
{
    for (int y = 0; y < s; y++)
        for (int x = 0; x < s; x++) {
            uint8_t v = (uint8_t)(58 - 36 * y / s);
            uint8_t *p = rgb + ((size_t)y * s + x) * 3;
            p[0] = v; p[1] = v; p[2] = (uint8_t)(v + 10);
        }
}

static void make_covers(const char *id, const uint8_t *pic, uint32_t len)
{
    int w = 0, h = 0;
    uint8_t *rgb = pic ? decode_image(pic, len, &w, &h) : NULL;
    if (!rgb) { w = h = COVER_SIZE; rgb = malloc((size_t)w * h * 3); placeholder(rgb, w); }
    uint8_t *out = malloc((size_t)COVER_SIZE * COVER_SIZE * 4);
    char path[1200];
    for (int l = 0; l < 4; l++) {
        int dw = cover_levels[l];
        resample(rgb, w, h, out, dw, COVER_SIZE);
        if (l == 0) snprintf(path, sizeof path, "%s/covers/%s.bin", cache_root, id);
        else snprintf(path, sizeof path, "%s/covers/%s_s%d.bin", cache_root, id, dw);
        write_bin(path, out, dw, COVER_SIZE);
    }
    free(out); free(rgb);
    snprintf(path, sizeof path, "%s/covers/%s_big.bin", cache_root, id);
    remove(path);                                          /* la grande del reproductor se rehace si cambió */
}

/* ---------- recorrido ---------- */

typedef struct { int disc, track; char *title, *file, *artist; uint32_t secs; } scan_track;

static int cmp_track(const void *a, const void *b)
{
    const scan_track *x = a, *y = b;
    if (x->disc != y->disc) return x->disc - y->disc;
    if (x->track != y->track) return x->track - y->track;
    return strcmp(x->file, y->file);
}

static int cmp_name(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* lista los FLAC de una carpeta (sin archivos ocultos ni "._" de macOS) */
static int list_flacs(const char *dir, char ***out)
{
    *out = NULL;
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0, cap = 32;
    char **v = malloc(cap * sizeof *v);
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !has_ext(e->d_name, ".flac")) continue;
        if (n == cap) { cap *= 2; v = realloc(v, cap * sizeof *v); }
        v[n++] = xstrdup(e->d_name);
    }
    closedir(d);
    qsort(v, n, sizeof *v, cmp_name);
    *out = v;
    return n;
}

static void find_albums(const char *rel, int depth)
{
    char path[1024];
    snprintf(path, sizeof path, "%s%s%s", music_root, rel[0] ? "/" : "", rel);
    DIR *d = opendir(path);
    if (!d) return;
    struct dirent *e;
    int flacs = 0;
    long newest = 0;                       /* fecha del archivo más reciente: detecta etiquetas cambiadas */
    char **subs = NULL; int nsub = 0, cap = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        if (has_ext(e->d_name, ".flac")) {
            char fp[1400]; struct stat fst;
            snprintf(fp, sizeof fp, "%s/%s", path, e->d_name);
            if (stat(fp, &fst) == 0 && (long)fst.st_mtime > newest) newest = (long)fst.st_mtime;
            flacs++;
            continue;
        }
        if (depth >= 3) continue;
        char sp[1400]; struct stat st;
        snprintf(sp, sizeof sp, "%s/%s", path, e->d_name);
        if (stat(sp, &st) == 0 && S_ISDIR(st.st_mode)) {
            if (nsub == cap) { cap = cap ? cap * 2 : 16; subs = realloc(subs, cap * sizeof *subs); }
            subs[nsub++] = xstrdup(e->d_name);
        }
    }
    closedir(d);
    if (flacs && nalbums < MAX_ALBUMS) {
        struct stat st; stat(path, &st);
        scan_album *a = &albums[nalbums++];
        memset(a, 0, sizeof *a);
        a->folder = xstrdup(rel);
        snprintf(a->id, sizeof a->id, "%08x", fnv1a(rel));
        snprintf(a->sig, sizeof a->sig, "%ld-%d-%ld", (long)st.st_mtime, flacs, newest);
    }
    for (int i = 0; i < nsub; i++) {
        char r[1024];
        snprintf(r, sizeof r, "%s%s%s", rel, rel[0] ? "/" : "", subs[i]);
        find_albums(r, depth + 1);
        free(subs[i]);
    }
    free(subs);
}

/* carga la caché anterior para reutilizar los álbumes sin cambios */
static void reuse_previous(void)
{
    char path[1100], line[4096], ver[16] = "";
    snprintf(path, sizeof path, "%s/version.txt", cache_root);
    FILE *vf = fopen(path, "r");
    if (vf) { if (!fgets(ver, sizeof ver, vf)) ver[0] = 0; fclose(vf); }
    ver[strcspn(ver, "\r\n")] = 0;
    /* caché de otra versión: releer todo. La 3 solo no tenía el género: se reutiliza y se lee el género aparte. */
    if (strcmp(ver, CACHE_VERSION) != 0 && strcmp(ver, "3") != 0) return;
    snprintf(path, sizeof path, "%s/albums.tsv", cache_root);
    FILE *f = fopen(path, "r");
    if (!f) return;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *c[9]; int n = 0; char *p = line;
        while (n < 9) { c[n++] = p; char *t = strchr(p, '\t'); if (!t) break; *t = 0; p = t + 1; }
        if (n < 7) continue;
        for (int i = 0; i < nalbums; i++) {
            scan_album *a = &albums[i];
            /* las playlists se releen siempre: sus títulos dependen de las etiquetas de otros álbumes */
            if (!a->reused && !a->playlist && strcmp(a->id, c[0]) == 0 && strcmp(a->sig, c[6]) == 0) {
                char cp[1200]; struct stat st;
                snprintf(cp, sizeof cp, "%s/covers/%s_s21.bin", cache_root, a->id);
                if (stat(cp, &st) != 0) break;
                a->album = xstrdup(c[1]); a->artist = xstrdup(c[2]); a->year = xstrdup(c[3]);
                a->ntracks = atoi(c[5]); a->reused = 1;
                a->genre = n >= 9 ? xstrdup(c[8]) : NULL;      /* NULL: falta leerlo (caché v3) */
                break;
            }
        }
    }
    fclose(f);
}

/* género de un álbum reutilizado de una caché sin esa columna: basta con las etiquetas del primer FLAC */
static void read_genre(scan_album *a)
{
    char dir[1200], path[1500];
    snprintf(dir, sizeof dir, "%s/%s", music_root, a->folder);
    char **files; int n = list_flacs(dir, &files);
    flac_info fi;
    a->genre = NULL;
    for (int i = 0; i < n; i++) {
        if (!a->genre) {
            snprintf(path, sizeof path, "%s/%s", dir, files[i]);
            if (read_flac(path, &fi, 0) == 0 && fi.genre[0]) a->genre = xstrdup(fi.genre);
            free(fi.pic);
        }
        free(files[i]);
    }
    free(files);
    if (!a->genre) a->genre = xstrdup("");
}

static void scan_one(scan_album *a)
{
    char dir[1200], path[1500];
    snprintf(dir, sizeof dir, "%s/%s", music_root, a->folder);
    char **files; int n = list_flacs(dir, &files);
    scan_track *t = calloc(n ? n : 1, sizeof *t);
    flac_info fi; uint8_t *pic = NULL; uint32_t pic_len = 0;
    char album[256] = "", artist[256] = "", year[8] = "", genre[64] = "";
    for (int i = 0; i < n; i++) {
        snprintf(path, sizeof path, "%s/%s", dir, files[i]);
        if (read_flac(path, &fi, pic == NULL) != 0) memset(&fi, 0, sizeof fi);
        if (fi.pic && !pic) { pic = fi.pic; pic_len = fi.pic_len; fi.pic = NULL; }
        free(fi.pic);
        if (!album[0] && fi.album[0]) snprintf(album, sizeof album, "%s", fi.album);
        if (!artist[0]) snprintf(artist, sizeof artist, "%s", fi.albumartist[0] ? fi.albumartist : fi.artist);
        if (!year[0] && fi.date[0]) snprintf(year, sizeof year, "%.4s", fi.date);
        if (!genre[0] && fi.genre[0]) snprintf(genre, sizeof genre, "%s", fi.genre);
        t[i].disc = fi.disc ? fi.disc : 1;
        t[i].track = fi.track ? fi.track : i + 1;
        t[i].secs = fi.seconds;
        t[i].file = files[i];
        t[i].artist = xstrdup(fi.artist);
        if (fi.title[0]) t[i].title = xstrdup(fi.title);
        else {                                         /* sin etiqueta: nombre del archivo */
            char tmp[512]; snprintf(tmp, sizeof tmp, "%s", files[i]);
            tmp[strlen(tmp) - 5] = 0;
            t[i].title = xstrdup(tmp);
        }
    }
    qsort(t, n, sizeof *t, cmp_track);
    snprintf(path, sizeof path, "%s/tracks/%s.tsv", cache_root, a->id);
    FILE *f = fopen(path, "w");
    for (int i = 0; f && i < n; i++)
        fprintf(f, "%d\t%d\t%s\t%u:%02u\t%s\t%s\n", t[i].disc, t[i].track, t[i].title,
                t[i].secs / 60, t[i].secs % 60, t[i].file, t[i].artist);
    if (f) fclose(f);
    make_covers(a->id, pic, pic_len);
    free(pic);
    /* sin etiqueta ALBUM/ARTIST: usar "Artista - Álbum" del nombre de la carpeta */
    const char *base = strrchr(a->folder, '/'); base = base ? base + 1 : a->folder;
    const char *dash = strstr(base, " - ");
    if (!album[0]) snprintf(album, sizeof album, "%s", dash ? dash + 3 : base);
    if (!artist[0] && dash) snprintf(artist, sizeof artist, "%.*s", (int)(dash - base), base);
    a->album = xstrdup(album); a->artist = xstrdup(artist); a->year = xstrdup(year); a->genre = xstrdup(genre);
    a->ntracks = n;
    for (int i = 0; i < n; i++) { free(t[i].title); free(t[i].file); free(t[i].artist); }
    free(t); free(files);
}

/* ---------- playlists (.m3u8) ---------- */

/* resuelve "x/../y" y "./" en una ruta relativa */
static void normalize_path(char *p)
{
    char *parts[128]; int n = 0;
    char *tok = strtok(p, "/");
    while (tok && n < 128) {
        if (!strcmp(tok, "..")) { if (n) n--; }
        else if (strcmp(tok, ".") && *tok) parts[n++] = tok;
        tok = strtok(NULL, "/");
    }
    char out[1024] = "";
    for (int i = 0; i < n; i++) { if (i) strncat(out, "/", sizeof out - strlen(out) - 1); strncat(out, parts[i], sizeof out - strlen(out) - 1); }
    strcpy(p, out);
}

static void find_playlists(const char *rel)
{
    char dir[1100];
    snprintf(dir, sizeof dir, "%s/%s", music_root, rel);
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || !(has_ext(e->d_name, ".m3u8") || has_ext(e->d_name, ".m3u"))) continue;
        if (nalbums >= MAX_ALBUMS) break;
        char relf[1200], full[2400]; struct stat st;
        snprintf(relf, sizeof relf, "%s/%s", rel, e->d_name);
        snprintf(full, sizeof full, "%s/%s", music_root, relf);
        if (stat(full, &st) != 0) continue;
        scan_album *a = &albums[nalbums++];
        memset(a, 0, sizeof *a);
        char key[1300]; snprintf(key, sizeof key, "pl:%s", relf);
        snprintf(a->id, sizeof a->id, "%08x", fnv1a(key));
        snprintf(a->sig, sizeof a->sig, "%ld-%ld", (long)st.st_mtime, (long)st.st_size);
        a->folder = xstrdup(".");
        a->plfile = xstrdup(relf);
        a->playlist = 1;
    }
    closedir(d);
}

static uint8_t *read_file(const char *path, uint32_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || n > (16 << 20)) { fclose(f); return NULL; }
    uint8_t *b = malloc(n);
    if (fread(b, 1, n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f);
    *len = (uint32_t)n;
    return b;
}

static void scan_playlist(scan_album *a)
{
    char full[2400], line[2048], name[256] = "";
    snprintf(full, sizeof full, "%s/%s", music_root, a->plfile);
    FILE *f = fopen(full, "r");
    char pldir[1200]; snprintf(pldir, sizeof pldir, "%s", a->plfile);
    char *slash = strrchr(pldir, '/'); if (slash) *slash = 0; else pldir[0] = 0;
    int cap = 64, n = 0;
    scan_track *t = calloc(cap, sizeof *t);
    while (f && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *l = line;
        if ((uint8_t)l[0] == 0xEF && (uint8_t)l[1] == 0xBB && (uint8_t)l[2] == 0xBF) l += 3;   /* BOM */
        if (!strncmp(l, "#PLAYLIST:", 10)) { snprintf(name, sizeof name, "%s", l + 10); continue; }
        if (!*l || l[0] == '#') continue;
        char rel[1300];
        if (l[0] == '/') {                                      /* ruta absoluta dentro de la tarjeta */
            size_t ml = strlen(music_root);
            if (strncmp(l, music_root, ml) != 0) continue;
            snprintf(rel, sizeof rel, "%s", l + ml + 1);
        } else snprintf(rel, sizeof rel, "%s%s%s", pldir, pldir[0] ? "/" : "", l);
        normalize_path(rel);
        char tp[2400]; snprintf(tp, sizeof tp, "%s/%s", music_root, rel);
        flac_info fi;
        if (read_flac(tp, &fi, 0) != 0) {
            /* exFAT no admite ciertos caracteres. Al copiar desde un Mac, macOS los guarda con su esquema
             * SFM (zona privada de Unicode): un punto o espacio al final del nombre → U+F029 / U+F028, y
             * " * < > ? \ | → U+F020…U+F027. El Mac los muestra normales, pero el Disc (Linux) ve esos
             * caracteres, así que una playlist hecha en el Mac no los encuentra ("O.N.I.F.C." → "O.N.I.F.C\uF029").
             * Se prueba con esa traducción y, por si la copia vino de otro sistema, quitando puntos/espacios finales. */
            char alt[2][1500];
            size_t o0 = 0, o1 = 0;
            for (const char *c = rel; *c; c++) {
                const char *end = strchr(c, '/');
                int last = end ? c == end - 1 : c[1] == 0;          /* último carácter del componente */
                const char *sfm = NULL;
                switch (*c) {
                case '"': sfm = "\xEF\x80\xA0"; break;  case '*': sfm = "\xEF\x80\xA1"; break;
                case '<': sfm = "\xEF\x80\xA3"; break;  case '>': sfm = "\xEF\x80\xA4"; break;
                case '?': sfm = "\xEF\x80\xA5"; break;  case '\\': sfm = "\xEF\x80\xA6"; break;
                case '|': sfm = "\xEF\x80\xA7"; break;
                case ' ': if (last) sfm = "\xEF\x80\xA8"; break;
                case '.': if (last && c > rel && c[-1] != '/') sfm = "\xEF\x80\xA9"; break;
                }
                if (sfm) { size_t n = strlen(sfm); if (o0 + n < sizeof alt[0]) { memcpy(alt[0] + o0, sfm, n); o0 += n; } }
                else if (o0 < sizeof alt[0] - 1) alt[0][o0++] = *c;
                if (*c == '/') while (o1 && (alt[1][o1 - 1] == '.' || alt[1][o1 - 1] == ' ')) o1--;
                if (o1 < sizeof alt[1] - 1) alt[1][o1++] = *c;
            }
            alt[0][o0] = 0; alt[1][o1] = 0;
            int found = -1;
            for (int k = 0; k < 2 && found < 0; k++) {
                if (!strcmp(alt[k], rel)) continue;
                snprintf(tp, sizeof tp, "%s/%s", music_root, alt[k]);
                if (read_flac(tp, &fi, 0) == 0) found = k;
            }
            if (found < 0) {
                printf("playlist %s: no se encontró %s\n", a->plfile, rel);
                continue;                                      /* archivo que no existe: se omite */
            }
            snprintf(rel, sizeof rel, "%s", alt[found]);
        }
        if (n == cap) { cap *= 2; t = realloc(t, cap * sizeof *t); }
        t[n].disc = 1; t[n].track = n + 1; t[n].secs = fi.seconds;
        t[n].file = xstrdup(rel);
        t[n].artist = xstrdup(fi.artist);
        if (fi.title[0]) t[n].title = xstrdup(fi.title);
        else { char *b = strrchr(rel, '/'); t[n].title = xstrdup(b ? b + 1 : rel); }
        n++;
    }
    if (f) fclose(f);
    char path[1500];
    snprintf(path, sizeof path, "%s/tracks/%s.tsv", cache_root, a->id);
    FILE *o = fopen(path, "w");
    for (int i = 0; o && i < n; i++)
        fprintf(o, "%d\t%d\t%s\t%u:%02u\t%s\t%s\n", t[i].disc, t[i].track, t[i].title,
                t[i].secs / 60, t[i].secs % 60, t[i].file, t[i].artist);
    if (o) fclose(o);
    /* portada: imagen con el mismo nombre (.jpg o .png) junto al .m3u8 */
    uint8_t *pic = NULL; uint32_t plen = 0;
    char img[2400]; snprintf(img, sizeof img, "%s", full);
    char *dot = strrchr(img, '.');
    const char *exts[] = { ".jpg", ".jpeg", ".png" };
    for (int i = 0; dot && i < 3 && !pic; i++) { strcpy(dot, exts[i]); pic = read_file(img, &plen); }
    make_covers(a->id, pic, plen);
    free(pic);
    if (!name[0]) {
        const char *b = strrchr(a->plfile, '/'); snprintf(name, sizeof name, "%s", b ? b + 1 : a->plfile);
        char *x = strrchr(name, '.'); if (x) *x = 0;
    }
    a->album = xstrdup(name); a->artist = xstrdup("Playlist"); a->year = xstrdup(""); a->genre = xstrdup("");
    a->ntracks = n;
    for (int i = 0; i < n; i++) { free(t[i].title); free(t[i].file); free(t[i].artist); }
    free(t);
}

static int cmp_album(const void *x, const void *y)
{
    const scan_album *a = x, *b = y;
    int c = strcmp(a->sortkey, b->sortkey);
    return c ? c : strcmp(a->folder, b->folder);
}

int scan_library(const char *music, const char *cache, scan_progress_fn progress, void *ud)
{
    music_root = music; cache_root = cache;
    char p[1100];
    snprintf(p, sizeof p, "%s/tracks", cache); mkdir_p(p);
    snprintf(p, sizeof p, "%s/covers", cache); mkdir_p(p);
    struct stat rst;
    if (stat(music, &rst) != 0 || !S_ISDIR(rst.st_mode)) return -1;   /* sin tarjeta: conservar la caché */
    albums = calloc(MAX_ALBUMS, sizeof *albums);
    nalbums = 0;
    find_albums("", 0);
    find_playlists("Playlists");
    if (nalbums == 0) { free(albums); albums = NULL; return 0; }      /* no tocar la caché anterior */
    reuse_previous();
    int todo = 0, done = 0;
    for (int i = 0; i < nalbums; i++) if (!albums[i].reused) todo++;
    for (int i = 0; i < nalbums; i++) {
        if (albums[i].reused) continue;
        if (progress) progress(done, todo, albums[i].playlist ? albums[i].plfile : albums[i].folder, ud);
        if (albums[i].playlist) scan_playlist(&albums[i]); else scan_one(&albums[i]);
        done++;
    }
    if (progress) progress(done, todo, NULL, ud);
    for (int i = 0; i < nalbums; i++) if (!albums[i].genre) read_genre(&albums[i]);
    for (int i = 0; i < nalbums; i++) {
        char *k = make_sortkey(albums[i].album);
        if (albums[i].playlist) {                      /* las playlists van primero en el carrusel */
            char *k2 = malloc(strlen(k) + 2); k2[0] = '\x01'; strcpy(k2 + 1, k); free(k); k = k2;
        }
        albums[i].sortkey = k;
    }
    qsort(albums, nalbums, sizeof *albums, cmp_album);
    snprintf(p, sizeof p, "%s/albums.tsv.tmp", cache);
    FILE *f = fopen(p, "w");
    for (int i = 0; f && i < nalbums; i++) {
        scan_album *a = &albums[i];
        fprintf(f, "%s\t%s\t%s\t%s\t%s\t%d\t%s\t%s\t%s\n", a->id, a->album, a->artist, a->year, a->folder, a->ntracks, a->sig,
                a->playlist ? "P" : "A", a->genre ? a->genre : "");
    }
    if (f) fclose(f);
    char fin[1100]; snprintf(fin, sizeof fin, "%s/albums.tsv", cache);
    rename(p, fin);
    snprintf(p, sizeof p, "%s/version.txt", cache);
    FILE *vf = fopen(p, "w");
    if (vf) { fputs(CACHE_VERSION "\n", vf); fclose(vf); }
    int total = nalbums;
    for (int i = 0; i < nalbums; i++) {
        scan_album *a = &albums[i];
        free(a->folder); free(a->album); free(a->artist); free(a->year); free(a->genre); free(a->sortkey); free(a->plfile);
    }
    free(albums); albums = NULL;
    return total;
}

/* ---------- portada grande para el reproductor ---------- */

unsigned char *cover_big(const char *src_path, const char *bin_path, int size)
{
    size_t n = (size_t)size * size * 4;
    uint8_t *out = malloc(n);
    FILE *f = fopen(bin_path, "rb");
    if (f) {                                                   /* ya está en la caché */
        uint32_t hdr = 0;
        int ok = fread(&hdr, 4, 1, f) == 1 && (int)(hdr >> 10 & 0x7ff) == size && fread(out, 1, n, f) == n;
        fclose(f);
        if (ok) return out;
    }
    uint8_t *pic = NULL; uint32_t plen = 0;
    if (has_ext(src_path, ".flac")) {
        flac_info fi;
        if (read_flac(src_path, &fi, 1) == 0) { pic = fi.pic; plen = fi.pic_len; }
    } else pic = read_file(src_path, &plen);
    int w = 0, h = 0;
    uint8_t *rgb = pic ? decode_image_min(pic, plen, &w, &h, size) : NULL;
    free(pic);
    if (!rgb) { free(out); return NULL; }
    resample(rgb, w, h, out, size, size);
    free(rgb);
    write_bin(bin_path, out, size, size);
    return out;
}
