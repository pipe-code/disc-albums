/* Biblioteca: lee albums.tsv, tracks/NNN.tsv y covers/NNN.bin (formato .bin de LVGL 8, color verdadero 32 bits).
 * En el simulador estos datos los genera tools/gen_data.py; en el aparato los generará la propia app. */
#include "app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static char root_dir[512];
static album_t *albums;
static int nalbums;
static int *view, nview;                 /* posiciones del carrusel → índices reales */
static filter_kind fkind;
static char fvalue[256];

static char *dupstr(const char *s) { size_t n = strlen(s) + 1; char *d = malloc(n); memcpy(d, s, n); return d; }

static int split_tabs(char *line, char **out, int max)
{
    int n = 0;
    char *p = line;
    line[strcspn(line, "\r\n")] = 0;
    while (n < max) {
        out[n++] = p;
        char *t = strchr(p, '\t');
        if (!t) break;
        *t = 0;
        p = t + 1;
    }
    return n;
}

int lib_load(const char *root)
{
    char path[640], line[2048];
    snprintf(root_dir, sizeof root_dir, "%s", root);
    snprintf(path, sizeof path, "%s/albums.tsv", root);
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "No se encontró %s\n", path); return -1; }
    int cap = 128;
    albums = calloc(cap, sizeof *albums);
    while (fgets(line, sizeof line, f)) {
        char *c[9];
        int nc = split_tabs(line, c, 9);
        if (nc < 6) continue;
        if (nalbums == cap) { cap *= 2; albums = realloc(albums, cap * sizeof *albums); }
        album_t *a = &albums[nalbums++];
        memset(a, 0, sizeof *a);
        a->id = dupstr(c[0]); a->album = dupstr(c[1]); a->artist = dupstr(c[2]);
        a->year = dupstr(c[3]); a->folder = dupstr(c[4]); a->ntracks = atoi(c[5]);
        a->playlist = nc >= 8 && c[7][0] == 'P';
        a->genre = dupstr(nc >= 9 ? c[8] : "");
    }
    fclose(f);
    lib_set_filter(FILTER_NONE, NULL);
    return nalbums;
}

int lib_count(void) { return nalbums; }
const char *lib_dir(void) { return root_dir; }
album_t *lib_get(int i) { return (i >= 0 && i < nalbums) ? &albums[i] : NULL; }

const int cover_levels[4] = { COVER_SIZE, 84, 42, 21 };

static lv_img_dsc_t *load_cover(const char *id, int level)
{
    char path[640];
    if (level == 0) snprintf(path, sizeof path, "%s/covers/%s.bin", root_dir, id);
    else snprintf(path, sizeof path, "%s/covers/%s_s%d.bin", root_dir, id, cover_levels[level]);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint32_t hdr;
    if (fread(&hdr, 4, 1, f) != 1) { fclose(f); return NULL; }
    uint32_t w = (hdr >> 10) & 0x7FF, h = (hdr >> 21) & 0x7FF;
    size_t size = (size_t)w * h * LV_COLOR_SIZE / 8;
    uint8_t *data = malloc(size);
    if (fread(data, 1, size, f) != size) { free(data); fclose(f); return NULL; }
    fclose(f);
    lv_img_dsc_t *d = calloc(1, sizeof *d);
    d->header.cf = LV_IMG_CF_TRUE_COLOR;
    d->header.w = w;
    d->header.h = h;
    d->data_size = size;
    d->data = data;
    return d;
}

const lv_img_dsc_t *lib_cover(int i, int level)
{
    album_t *a = lib_get(i);
    if (!a) return NULL;
    if (!a->cover[level]) a->cover[level] = load_cover(a->id, level);
    return a->cover[level];
}

const char *lib_field(int i, filter_kind kind)
{
    album_t *a = lib_get(i);
    if (!a || a->playlist) return NULL;
    const char *v = kind == FILTER_ARTIST ? a->artist : kind == FILTER_GENRE ? a->genre : NULL;
    return v && v[0] ? v : NULL;
}

void lib_set_filter(filter_kind kind, const char *value)
{
    fkind = value && value[0] ? kind : FILTER_NONE;
    snprintf(fvalue, sizeof fvalue, "%s", fkind ? value : "");
    free(view);
    view = malloc((nalbums ? nalbums : 1) * sizeof *view);
    nview = 0;
    for (int i = 0; i < nalbums; i++) {
        const char *v = lib_field(i, fkind);
        if (fkind == FILTER_NONE || (v && !strcasecmp(v, fvalue))) view[nview++] = i;
    }
}

filter_kind lib_filter_kind(void) { return fkind; }
const char *lib_filter_value(void) { return fvalue; }
int lib_view_count(void) { return nview; }
int lib_view_index(int pos) { return pos >= 0 && pos < nview ? view[pos] : -1; }
int lib_view_find(int index) { for (int p = 0; p < nview; p++) if (view[p] == index) return p; return -1; }

/* Mantiene en memoria solo las portadas cercanas a la posición actual del carrusel. */
void lib_keep_view_covers(int center, int radius)
{
    static unsigned char *keep;
    static int keep_cap;
    if (keep_cap < nalbums) { keep = realloc(keep, nalbums); keep_cap = nalbums; }
    memset(keep, 0, nalbums);
    for (int p = center - radius; p <= center + radius; p++) if (p >= 0 && p < nview) keep[view[p]] = 1;
    for (int i = 0; i < nalbums; i++) {
        if (keep[i]) continue;
        for (int l = 0; l < 4; l++) {
            lv_img_dsc_t *c = albums[i].cover[l];
            if (!c) continue;
            lv_img_cache_invalidate_src(c);
            free((void *)c->data);
            free(c);
            albums[i].cover[l] = NULL;
        }
    }
}

const track_t *lib_tracks(int i, int *n)
{
    album_t *a = lib_get(i);
    if (!a) { *n = 0; return NULL; }
    if (!a->tracks) {
        char path[640], line[2048];
        snprintf(path, sizeof path, "%s/tracks/%s.tsv", root_dir, a->id);
        FILE *f = fopen(path, "r");
        int cap = a->ntracks > 0 ? a->ntracks : 16, cnt = 0;
        a->tracks = calloc(cap, sizeof(track_t));
        while (f && fgets(line, sizeof line, f)) {
            char *c[6];
            int nc = split_tabs(line, c, 6);
            if (nc < 5) continue;
            if (cnt == cap) { cap *= 2; a->tracks = realloc(a->tracks, cap * sizeof(track_t)); }
            track_t *t = &a->tracks[cnt++];
            t->disc = atoi(c[0]); t->track = atoi(c[1]);
            t->title = dupstr(c[2]); t->duration = dupstr(c[3]); t->file = dupstr(c[4]);
            t->artist = dupstr(nc >= 6 ? c[5] : "");
        }
        if (f) fclose(f);
        a->ntracks = cnt;
    }
    *n = a->ntracks;
    return a->tracks;
}
