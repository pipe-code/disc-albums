/* Ecualizador: aplica el perfil que el usuario dejó activo en los ajustes del Disc.
 * El reproductor original guarda los perfiles en song.db, tabla PEQ: MASTER_GAIN (dB) y PARAMS_JSON con
 * las bandas ({"filterType":0,"frequency":32,"gain":"-6.0","qValue":"0.7"}, …). SYSCONFIG.EQ_TYPE dice cuál
 * está activo (0 = apagado) y coincide con STYLE_PRESET de la fila que tiene las bandas.
 * Filtros biquad (fórmulas de RBJ) sobre PCM estéreo de 32 bits, en doble precisión por las bandas graves. */
#include "eq_disc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BANDS 16

typedef struct { int type; double freq, gain, q; } band;
typedef struct { double b0, b1, b2, a1, a2; } coef;

static band bands[MAX_BANDS];
static int nbands, active;
static double master = 1.0;
static coef cf[MAX_BANDS];
static double z[MAX_BANDS][2][2];          /* estado por banda y canal */
static int ncf;
static unsigned int cf_rate;

/* lee un número que puede venir entre comillas: "gain":"-6.0" o "gain":-6 */
static int json_num(const char *obj, const char *end, const char *key, double *out)
{
    char k[32];
    snprintf(k, sizeof k, "\"%s\"", key);
    const char *p = strstr(obj, k);
    if (!p || p >= end) return 0;
    p += strlen(k);
    while (*p == ' ' || *p == ':' || *p == '"') p++;
    char *e;
    double v = strtod(p, &e);
    if (e == p) return 0;
    *out = v;
    return 1;
}

static int parse_bands(const char *js)
{
    nbands = 0;
    const char *p = js;
    while (nbands < MAX_BANDS && (p = strchr(p, '{'))) {
        const char *e = strchr(p, '}');
        if (!e) break;
        double t = 0, f, g, q = 0.7;
        json_num(p, e, "filterType", &t);
        json_num(p, e, "qValue", &q);
        if (json_num(p, e, "frequency", &f) && json_num(p, e, "gain", &g) && f > 0) {
            if (q <= 0.05) q = 0.7;
            bands[nbands++] = (band){ (int)t, f, g, q };
        }
        p = e + 1;
    }
    return nbands;
}

static void design(unsigned int rate)
{
    ncf = 0;
    for (int i = 0; i < nbands; i++) {
        const band *b = &bands[i];
        if (fabs(b->gain) < 0.05 || b->freq >= rate * 0.45) continue;     /* banda plana o fuera de rango */
        double A = pow(10.0, b->gain / 40.0), w = 2 * M_PI * b->freq / rate;
        double cw = cos(w), al = sin(w) / (2 * b->q), sa = 2 * sqrt(A) * al;
        double b0, b1, b2, a0, a1, a2;
        if (b->type == 1) {                    /* estante bajo */
            b0 = A * ((A + 1) - (A - 1) * cw + sa); b1 = 2 * A * ((A - 1) - (A + 1) * cw); b2 = A * ((A + 1) - (A - 1) * cw - sa);
            a0 = (A + 1) + (A - 1) * cw + sa;       a1 = -2 * ((A - 1) + (A + 1) * cw);    a2 = (A + 1) + (A - 1) * cw - sa;
        } else if (b->type == 2) {             /* estante alto */
            b0 = A * ((A + 1) + (A - 1) * cw + sa); b1 = -2 * A * ((A - 1) + (A + 1) * cw); b2 = A * ((A + 1) + (A - 1) * cw - sa);
            a0 = (A + 1) - (A - 1) * cw + sa;       a1 = 2 * ((A - 1) - (A + 1) * cw);      a2 = (A + 1) - (A - 1) * cw - sa;
        } else {                               /* campana (peaking) */
            b0 = 1 + al * A; b1 = -2 * cw; b2 = 1 - al * A;
            a0 = 1 + al / A; a1 = -2 * cw; a2 = 1 - al / A;
        }
        cf[ncf++] = (coef){ b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
    }
    memset(z, 0, sizeof z);
    cf_rate = rate;
}

int eq_set(double master_db, const char *params_json)
{
    active = 0;
    if (!params_json || parse_bands(params_json) == 0) return 0;
    master = pow(10.0, master_db / 20.0);
    cf_rate = 0;
    active = 1;
    return nbands;
}

void eq_reset(void) { memset(z, 0, sizeof z); }

int eq_active(void) { return active; }

void eq_process(int32_t *buf, unsigned int nfr, unsigned int rate)
{
    if (!active) return;
    if (rate != cf_rate) design(rate);
    const double in_s = 1.0 / 2147483648.0;
    for (unsigned int i = 0; i < nfr; i++) {
        for (int c = 0; c < 2; c++) {
            double x = buf[i * 2 + c] * in_s;
            for (int k = 0; k < ncf; k++) {               /* forma directa II transpuesta */
                const coef *q = &cf[k];
                double *s = z[k][c];
                double y = q->b0 * x + s[0];
                s[0] = q->b1 * x - q->a1 * y + s[1];
                s[1] = q->b2 * x - q->a2 * y;
                x = y;
            }
            x *= master;
            if (x > 0.9999999) x = 0.9999999; else if (x < -1.0) x = -1.0;
            buf[i * 2 + c] = (int32_t)(x * 2147483648.0);
        }
    }
}

void eq_describe(char *out, size_t n)
{
    size_t o = (size_t)snprintf(out, n, "master %+.1f dB:", 20 * log10(master));
    for (int i = 0; i < nbands && o < n; i++)
        o += (size_t)snprintf(out + o, n - o, " %g Hz %+.1f (t%d q%.2g)", bands[i].freq, bands[i].gain, bands[i].type, bands[i].q);
}
