/* Batería y brillo en el Disc. El medidor (cw221X-bat) solo tiene "capacity": como en el ejemplo de FiiO,
 * se considera que está cargando cuando la corriente es positiva. */
#include "hw.h"
#include "disc_hw.h"
#include <stdio.h>

#define BATTERY "/sys/class/power_supply/cw221X-bat"

int hw_battery(int *percent, int *charging)
{
    FILE *f = fopen(BATTERY "/capacity", "r");
    int p = -1;
    if (f) { if (fscanf(f, "%d", &p) != 1) p = -1; fclose(f); }
    if (p < 0 || p > 100) return -1;
    int cur = 0;
    *percent = p;
    *charging = disc_hw_battery_current_raw(&cur) == 0 && cur > 0;
    return 0;
}

int hw_brightness_get(void)
{
    unsigned int v = 0;
    return disc_hw_backlight_get(&v) == 0 ? (int)v : -1;
}

void hw_brightness_set(int percent)
{
    if (percent < 5) percent = 5;                  /* nunca a negro: la pantalla parecería apagada */
    if (percent > 100) percent = 100;
    disc_hw_backlight_set((unsigned int)percent);
}
