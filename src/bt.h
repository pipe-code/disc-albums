/* Bluetooth (salida A2DP). Implementaciones: device/bt_disc.c (servicios reales vía bt.sh)
 * y sim/bt_sim.c (dispositivos de prueba). Nunca se conecta sola: solo cuando el usuario toca un dispositivo. */
#ifndef DISC_ALBUMS_BT_H
#define DISC_ALBUMS_BT_H

#define BT_MAX_DEVS 32

typedef enum { BT_OFF, BT_STARTING, BT_IDLE, BT_SCANNING, BT_PAIRING, BT_CONNECTING, BT_FAILED } bt_state;

typedef struct {
    char addr[18];
    char name[64];
    int paired;
} bt_dev;

typedef struct {
    bt_state state;
    int ndevs;
    bt_dev devs[BT_MAX_DEVS];
    char link[18];          /* dirección conectada ("" = ninguna) */
    char error[24];         /* último error: "pair", "connect", "busy", "firmware"… */
    unsigned version;       /* cambia cada vez que algo cambia */
} bt_status;

void bt_init(const char *app_dir);
void bt_start(void);                 /* enciende el Bluetooth (si no lo está) y busca */
void bt_scan(void);
void bt_connect(const char *addr);
void bt_disconnect(void);
void bt_stop(void);                  /* apaga todo (también al salir de la app) */
void bt_get(bt_status *out);

#endif
