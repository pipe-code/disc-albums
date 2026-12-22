/* Batería y brillo simulados. */
#include "../src/hw.h"
#include <stdio.h>

static int bright = 60;
int hw_battery(int *percent, int *charging) { *percent = 76; *charging = 0; return 0; }
int hw_brightness_get(void) { return bright; }
void hw_brightness_set(int p) { bright = p < 5 ? 5 : p > 100 ? 100 : p; printf("brillo: %d\n", bright); }
