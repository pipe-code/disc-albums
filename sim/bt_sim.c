/* Bluetooth simulado para el Mac: aparecen dispositivos de prueba y la conexión tarda un poco. */
#include "../src/bt.h"
#include "../src/player.h"
#include "../src/app.h"
#include <stdio.h>
#include <string.h>

static bt_status st = { .state = BT_OFF };
static uint32_t until;
static char target[18];
static lv_timer_t *tm;

static void tick(lv_timer_t *t)
{
    (void)t;
    if (!until || lv_tick_get() < until) return;
    until = 0;
    if (st.state == BT_STARTING || st.state == BT_SCANNING) {
        static const bt_dev demo[] = {
            { "11:22:33:44:55:66", "Soundbar", 0 },
            { "AA:BB:CC:DD:EE:01", "WH-1000XM4", 1 },
            { "AA:BB:CC:DD:EE:02", "JBL Flip 6", 0 },
        };
        st.ndevs = 3; memcpy(st.devs, demo, sizeof demo);
        st.state = BT_IDLE;
    } else if (st.state == BT_PAIRING || st.state == BT_CONNECTING) {
        snprintf(st.link, sizeof st.link, "%s", target);
        for (int i = 0; i < st.ndevs; i++) if (!strcmp(st.devs[i].addr, target)) st.devs[i].paired = 1;
        st.state = BT_IDLE;
        player_set_output(st.link);
    }
    st.version++;
}

void bt_init(const char *d) { (void)d; }
void bt_start(void)
{
    if (!tm) tm = lv_timer_create(tick, 100, NULL);
    st.state = st.state == BT_OFF ? BT_STARTING : BT_SCANNING;
    st.ndevs = 0; until = lv_tick_get() + 2000; st.version++;
}
void bt_scan(void) { if (st.state == BT_IDLE) { st.state = BT_SCANNING; st.ndevs = 0; until = lv_tick_get() + 2000; st.version++; } }
void bt_connect(const char *a)
{
    if (st.state != BT_IDLE) return;
    snprintf(target, sizeof target, "%s", a);
    st.state = BT_CONNECTING; until = lv_tick_get() + 1500; st.version++;
}
void bt_disconnect(void) { st.link[0] = 0; st.version++; player_set_output(NULL); }
void bt_stop(void) { st.state = BT_OFF; st.link[0] = 0; st.ndevs = 0; st.version++; player_set_output(NULL); }
void bt_get(bt_status *out) { *out = st; }
