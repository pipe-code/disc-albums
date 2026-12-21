/* Bluetooth en el Disc: lanza bt.sh (junto a la app) y conversa con él por tuberías.
 * Un hilo lee sus eventos y actualiza el estado; la interfaz lo consulta con bt_get(). */
#include "bt.h"
#include "player.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static char script[600];
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static bt_status st = { .state = BT_OFF };
static pid_t child = -1;
static int to_child = -1;
static pthread_t reader;
static int scan_pending;

void bt_init(const char *app_dir) { snprintf(script, sizeof script, "%s/bt.sh", app_dir); }

static void send_cmd(const char *cmd, const char *arg)
{
    char line[64];
    snprintf(line, sizeof line, "%s%s%s\n", cmd, arg ? " " : "", arg ? arg : "");
    if (to_child >= 0 && write(to_child, line, strlen(line)) < 0) perror("bt write");
}

static void *read_events(void *arg)
{
    FILE *in = arg;
    char line[256];
    while (fgets(line, sizeof line, in)) {
        line[strcspn(line, "\r\n")] = 0;
        printf("bt: %s\n", line);
        char *f[4] = { line, NULL, NULL, NULL };
        for (int i = 1; i < 4; i++) { char *t = f[i - 1] ? strchr(f[i - 1], '\t') : NULL; if (t) { *t = 0; f[i] = t + 1; } }
        pthread_mutex_lock(&mu);
        if (!strcmp(f[0], "READY")) {
            st.state = BT_IDLE;
            if (scan_pending) { scan_pending = 0; st.ndevs = 0; send_cmd("scan", NULL); }
        } else if (!strcmp(f[0], "FAIL")) {
            st.state = BT_FAILED; snprintf(st.error, sizeof st.error, "%s", f[1] ? f[1] : "");
        } else if (!strcmp(f[0], "STATE") && f[1]) {
            st.state = !strcmp(f[1], "scanning") ? BT_SCANNING : !strcmp(f[1], "pairing") ? BT_PAIRING
                     : !strcmp(f[1], "connecting") ? BT_CONNECTING : BT_IDLE;
            if (st.state == BT_SCANNING) st.ndevs = 0;
        } else if (!strcmp(f[0], "DEV") && f[1] && f[2] && f[3] && st.ndevs < BT_MAX_DEVS) {
            bt_dev *d = &st.devs[st.ndevs++];
            snprintf(d->addr, sizeof d->addr, "%s", f[1]);
            d->paired = f[2][0] == '1';
            snprintf(d->name, sizeof d->name, "%s", f[3]);
        } else if (!strcmp(f[0], "LINK")) {
            snprintf(st.link, sizeof st.link, "%s", f[1] ? f[1] : "");
            st.error[0] = 0;
            player_set_output(st.link[0] ? st.link : NULL);      /* el audio sigue a la conexión */
        } else if (!strcmp(f[0], "ERR")) {
            snprintf(st.error, sizeof st.error, "%s", f[1] ? f[1] : "");
        }
        st.version++;
        pthread_mutex_unlock(&mu);
    }
    fclose(in);
    int status;
    waitpid(child, &status, 0);
    pthread_mutex_lock(&mu);
    if (st.link[0]) player_set_output(NULL);                   /* si se cae el servicio, vuelve al cable */
    if (st.state != BT_FAILED) st.state = BT_OFF;
    st.link[0] = 0; st.ndevs = 0; child = -1; st.version++;
    pthread_mutex_unlock(&mu);
    return NULL;
}

void bt_start(void)
{
    pthread_mutex_lock(&mu);
    if (child > 0) {                                           /* ya encendido: solo buscar */
        if (st.state == BT_IDLE) { st.ndevs = 0; send_cmd("scan", NULL); }
        else scan_pending = 1;
        pthread_mutex_unlock(&mu);
        return;
    }
    int in[2], out[2];
    if (pipe(in) || pipe(out)) { pthread_mutex_unlock(&mu); return; }
    pid_t p = fork();
    if (p == 0) {
        dup2(in[0], 0); dup2(out[1], 1);
        close(in[0]); close(in[1]); close(out[0]); close(out[1]);
        execl("/bin/sh", "sh", script, (char *)NULL);
        _exit(127);
    }
    close(in[0]); close(out[1]);
    child = p; to_child = in[1];
    st.state = BT_STARTING; st.error[0] = 0; st.ndevs = 0; st.version++;
    scan_pending = 1;
    pthread_create(&reader, NULL, read_events, fdopen(out[0], "r"));
    pthread_detach(reader);
    pthread_mutex_unlock(&mu);
}

void bt_scan(void)
{
    pthread_mutex_lock(&mu);
    if (child > 0 && st.state == BT_IDLE) send_cmd("scan", NULL);
    pthread_mutex_unlock(&mu);
}

void bt_connect(const char *addr)
{
    pthread_mutex_lock(&mu);
    if (child > 0 && st.state == BT_IDLE) {
        if (st.link[0] && strcmp(st.link, addr)) send_cmd("disconnect", st.link);
        send_cmd("connect", addr);
        st.state = BT_CONNECTING; st.error[0] = 0; st.version++;
    }
    pthread_mutex_unlock(&mu);
}

void bt_disconnect(void)
{
    pthread_mutex_lock(&mu);
    if (child > 0 && st.link[0]) send_cmd("disconnect", st.link);
    pthread_mutex_unlock(&mu);
    player_set_output(NULL);
}

void bt_stop(void)
{
    pthread_mutex_lock(&mu);
    pid_t p = child;
    if (to_child >= 0) { close(to_child); to_child = -1; }
    pthread_mutex_unlock(&mu);
    player_set_output(NULL);
    if (p > 0) kill(p, SIGTERM);                               /* bt.sh apaga los servicios al salir */
}

void bt_get(bt_status *out)
{
    pthread_mutex_lock(&mu);
    *out = st;
    pthread_mutex_unlock(&mu);
}
