#ifndef DISC_ALBUMS_EQ_H
#define DISC_ALBUMS_EQ_H
#include <stddef.h>
#include <stdint.h>

int eq_set(double master_db, const char *params_json);   /* devuelve cuántas bandas leyó (0 = sin ecualizador) */
int eq_active(void);
void eq_reset(void);                                      /* borrar el estado de los filtros (salto/seek) */
void eq_process(int32_t *buf, unsigned int nfr, unsigned int rate);   /* PCM estéreo de 32 bits, en el sitio */
void eq_describe(char *out, size_t n);

#endif
