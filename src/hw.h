/* Batería y brillo. Implementaciones: device/hw_disc.c (sysfs + libdisc_hw) y sim/hw_sim.c (valores de prueba). */
#ifndef DISC_ALBUMS_HW_H
#define DISC_ALBUMS_HW_H

int hw_battery(int *percent, int *charging);   /* 0 = ok */
int hw_brightness_get(void);                    /* 0–100, o -1 si no se pudo leer */
void hw_brightness_set(int percent);

#endif
