/* "Lo que suena" para parlantes Bluetooth (AVRCP): el Echo Show mostraba NOT_SUPPORTED porque nadie le
 * daba la información. Se registra un reproductor en BlueZ (org.bluez.Media1.RegisterPlayer) con las
 * propiedades MPRIS (título, artista, álbum, duración, posición, estado) y BlueZ se las pasa al parlante.
 * Los botones del parlante (⏮ ⏯ ⏭) llegan como llamadas Play/Pause/Next/Previous y controlan el Disc.
 *
 * libdbus se carga con dlopen desde el firmware (el SDK no trae sus encabezados): abajo se declaran solo
 * los tipos y funciones que se usan, con la misma forma que en dbus/dbus.h (API estable desde hace años). */
#include "app.h"
#include "player.h"
#include "bt.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* ---- lo mínimo de dbus/dbus.h ---- */
typedef uint32_t dbus_bool_t;
typedef struct DBusConnection DBusConnection;
typedef struct DBusMessage DBusMessage;
typedef struct {
    const char *name, *message;
    unsigned int d1 : 1, d2 : 1, d3 : 1, d4 : 1, d5 : 1;
    void *padding1;
} DBusError;
typedef struct {
    void *dummy1, *dummy2;
    uint32_t dummy3;
    int dummy4, dummy5, dummy6, dummy7, dummy8, dummy9, dummy10, dummy11, pad1;
    void *pad2, *pad3;
} DBusMessageIter;
typedef enum { HANDLED, NOT_YET_HANDLED, NEED_MEMORY } DBusHandlerResult;
typedef struct {
    void (*unregister)(DBusConnection *, void *);
    DBusHandlerResult (*message)(DBusConnection *, DBusMessage *, void *);
    void (*p1)(void *), (*p2)(void *), (*p3)(void *), (*p4)(void *);
} DBusObjectPathVTable;
#define T_STRING 's'
#define T_OBJPATH 'o'
#define T_BOOL 'b'
#define T_INT32 'i'
#define T_INT64 'x'
#define T_DOUBLE 'd'
#define T_ARRAY 'a'
#define T_VARIANT 'v'
#define T_DICT 'e'

static struct {
    void (*error_init)(DBusError *);
    dbus_bool_t (*error_is_set)(const DBusError *);
    void (*error_free)(DBusError *);
    DBusConnection *(*bus_get_private)(int, DBusError *);
    void (*conn_close)(DBusConnection *);
    void (*conn_unref)(DBusConnection *);
    dbus_bool_t (*register_path)(DBusConnection *, const char *, const DBusObjectPathVTable *, void *);
    dbus_bool_t (*read_write_dispatch)(DBusConnection *, int);
    dbus_bool_t (*send)(DBusConnection *, DBusMessage *, uint32_t *);
    DBusMessage *(*send_block)(DBusConnection *, DBusMessage *, int, DBusError *);
    void (*flush)(DBusConnection *);
    DBusMessage *(*new_call)(const char *, const char *, const char *, const char *);
    DBusMessage *(*new_return)(DBusMessage *);
    DBusMessage *(*new_error)(DBusMessage *, const char *, const char *);
    DBusMessage *(*new_signal)(const char *, const char *, const char *);
    void (*unref)(DBusMessage *);
    const char *(*get_interface)(DBusMessage *);
    const char *(*get_member)(DBusMessage *);
    int (*get_type)(DBusMessage *);
    void (*iter_init_append)(DBusMessage *, DBusMessageIter *);
    dbus_bool_t (*iter_init)(DBusMessage *, DBusMessageIter *);
    dbus_bool_t (*open)(DBusMessageIter *, int, const char *, DBusMessageIter *);
    dbus_bool_t (*close)(DBusMessageIter *, DBusMessageIter *);
    dbus_bool_t (*append)(DBusMessageIter *, int, const void *);
    int (*arg_type)(DBusMessageIter *);
    void (*get_basic)(DBusMessageIter *, void *);
    dbus_bool_t (*next)(DBusMessageIter *);
    void (*recurse)(DBusMessageIter *, DBusMessageIter *);
    dbus_bool_t (*threads_init)(void);
} db;

static int load_dbus(void)
{
    void *l = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
    if (!l) { printf("avrcp: sin libdbus (%s)\n", dlerror()); return -1; }
#define S(f, n) if (!(*(void **)&db.f = dlsym(l, n))) { printf("avrcp: falta %s\n", n); return -1; }
    S(error_init, "dbus_error_init") S(error_is_set, "dbus_error_is_set") S(error_free, "dbus_error_free")
    S(bus_get_private, "dbus_bus_get_private") S(conn_close, "dbus_connection_close")
    S(conn_unref, "dbus_connection_unref") S(register_path, "dbus_connection_register_object_path")
    S(read_write_dispatch, "dbus_connection_read_write_dispatch") S(send, "dbus_connection_send")
    S(send_block, "dbus_connection_send_with_reply_and_block") S(flush, "dbus_connection_flush")
    S(new_call, "dbus_message_new_method_call") S(new_return, "dbus_message_new_method_return")
    S(new_error, "dbus_message_new_error") S(new_signal, "dbus_message_new_signal") S(unref, "dbus_message_unref")
    S(get_interface, "dbus_message_get_interface") S(get_member, "dbus_message_get_member")
    S(get_type, "dbus_message_get_type")
    S(iter_init_append, "dbus_message_iter_init_append") S(iter_init, "dbus_message_iter_init")
    S(open, "dbus_message_iter_open_container") S(close, "dbus_message_iter_close_container")
    S(append, "dbus_message_iter_append_basic") S(arg_type, "dbus_message_iter_get_arg_type")
    S(get_basic, "dbus_message_iter_get_basic") S(next, "dbus_message_iter_next")
    S(recurse, "dbus_message_iter_recurse") S(threads_init, "dbus_threads_init_default")
#undef S
    return 0;
}

/* ---- propiedades MPRIS ---- */
#define PLAYER_PATH "/org/discalbums/player"
#define MPRIS "org.mpris.MediaPlayer2.Player"

typedef struct { player_info pi; char title[256], artist[256], album[256]; } snapshot;
static snapshot prev;            /* último estado visto, para avisar solo de los cambios */

static void take(snapshot *s)
{
    memset(s, 0, sizeof *s);
    player_get(&s->pi);
    if (s->pi.album < 0) return;
    album_t *a = lib_get(s->pi.album);
    int n; const track_t *t = lib_tracks(s->pi.album, &n);      /* ya cargadas por la interfaz al reproducir */
    if (!a || !t || s->pi.track < 0 || s->pi.track >= n) return;
    snprintf(s->title, sizeof s->title, "%s", t[s->pi.track].title);
    snprintf(s->artist, sizeof s->artist, "%s", a->playlist && t[s->pi.track].artist[0] ? t[s->pi.track].artist : a->artist);
    snprintf(s->album, sizeof s->album, "%s", a->album);
}

static const char *status_str(const snapshot *s)
{
    return s->pi.state == PL_PLAYING ? "Playing" : s->pi.state == PL_PAUSED ? "Paused" : "Stopped";
}

static void var_str(DBusMessageIter *it, int type, const char *sig, const char *v)
{
    DBusMessageIter var;
    db.open(it, T_VARIANT, sig, &var);
    db.append(&var, type, &v);
    db.close(it, &var);
}

static void dict_entry_begin(DBusMessageIter *dict, DBusMessageIter *e, const char *key)
{
    db.open(dict, T_DICT, NULL, e);
    db.append(e, T_STRING, &key);
}

static void add_str(DBusMessageIter *dict, const char *key, const char *v)
{
    DBusMessageIter e; dict_entry_begin(dict, &e, key); var_str(&e, T_STRING, "s", v); db.close(dict, &e);
}

static void add_bool(DBusMessageIter *dict, const char *key, int v)
{
    DBusMessageIter e, var; dbus_bool_t b = v != 0;
    dict_entry_begin(dict, &e, key);
    db.open(&e, T_VARIANT, "b", &var); db.append(&var, T_BOOL, &b); db.close(&e, &var);
    db.close(dict, &e);
}

static void add_i64(DBusMessageIter *dict, const char *key, int64_t v)
{
    DBusMessageIter e, var;
    dict_entry_begin(dict, &e, key);
    db.open(&e, T_VARIANT, "x", &var); db.append(&var, T_INT64, &v); db.close(&e, &var);
    db.close(dict, &e);
}

/* variante a{sv} con los datos de la canción */
static void metadata_variant(DBusMessageIter *it, const snapshot *s)
{
    DBusMessageIter var, md, me, mv, arr;
    db.open(it, T_VARIANT, "a{sv}", &var);
    db.open(&var, T_ARRAY, "{sv}", &md);
    add_str(&md, "xesam:title", s->title);
    add_str(&md, "xesam:album", s->album);
    /* xesam:artist es una lista de textos */
    const char *k = "xesam:artist", *ar = s->artist;
    db.open(&md, T_DICT, NULL, &me); db.append(&me, T_STRING, &k);
    db.open(&me, T_VARIANT, "as", &mv); db.open(&mv, T_ARRAY, "s", &arr); db.append(&arr, T_STRING, &ar);
    db.close(&mv, &arr); db.close(&me, &mv); db.close(&md, &me);
    char tid[64]; snprintf(tid, sizeof tid, "/org/discalbums/track/%d", s->pi.track < 0 ? 0 : s->pi.track);
    const char *tp = tid, *tk = "mpris:trackid";
    db.open(&md, T_DICT, NULL, &me); db.append(&me, T_STRING, &tk);
    db.open(&me, T_VARIANT, "o", &mv); db.append(&mv, T_OBJPATH, &tp); db.close(&me, &mv); db.close(&md, &me);
    add_i64(&md, "mpris:length", (int64_t)s->pi.dur * 1000000);
    int32_t num = s->pi.track + 1; const char *nk = "xesam:trackNumber";
    db.open(&md, T_DICT, NULL, &me); db.append(&me, T_STRING, &nk);
    db.open(&me, T_VARIANT, "i", &mv); db.append(&mv, T_INT32, &num); db.close(&me, &mv); db.close(&md, &me);
    db.close(&var, &md);
    db.close(it, &var);
}

static void add_metadata(DBusMessageIter *dict, const snapshot *s)
{
    DBusMessageIter e;
    dict_entry_begin(dict, &e, "Metadata");
    metadata_variant(&e, s);
    db.close(dict, &e);
}

static void add_all(DBusMessageIter *dict, const snapshot *s)
{
    add_str(dict, "PlaybackStatus", status_str(s));
    add_str(dict, "LoopStatus", s->pi.repeat == REPEAT_ONE ? "Track" : s->pi.repeat == REPEAT_ALL ? "Playlist" : "None");
    add_bool(dict, "Shuffle", s->pi.shuffle);
    add_i64(dict, "Position", (int64_t)s->pi.pos_ms * 1000);
    add_metadata(dict, s);
    add_bool(dict, "CanGoNext", 1); add_bool(dict, "CanGoPrevious", 1);
    add_bool(dict, "CanPlay", 1); add_bool(dict, "CanPause", 1); add_bool(dict, "CanSeek", 0);
    add_bool(dict, "CanControl", 1);
}

static DBusConnection *conn;
static int registered;

static void emit_changed(const snapshot *s, int meta)
{
    DBusMessage *m = db.new_signal(PLAYER_PATH, "org.freedesktop.DBus.Properties", "PropertiesChanged");
    if (!m) return;
    DBusMessageIter it, dict, inv; const char *iface = MPRIS;
    db.iter_init_append(m, &it);
    db.append(&it, T_STRING, &iface);
    db.open(&it, T_ARRAY, "{sv}", &dict);
    add_str(&dict, "PlaybackStatus", status_str(s));
    add_i64(&dict, "Position", (int64_t)s->pi.pos_ms * 1000);
    if (meta) add_metadata(&dict, s);
    db.close(&it, &dict);
    db.open(&it, T_ARRAY, "s", &inv); db.close(&it, &inv);
    db.send(conn, m, NULL);
    db.unref(m);
}

/* llamadas de BlueZ (botones del parlante) y lecturas de propiedades */
static DBusHandlerResult on_message(DBusConnection *c, DBusMessage *m, void *ud)
{
    (void)ud;
    if (db.get_type(m) != 1 /* METHOD_CALL */) return NOT_YET_HANDLED;
    const char *iface = db.get_interface(m), *mem = db.get_member(m);
    if (!mem) return NOT_YET_HANDLED;
    DBusMessage *r = NULL;
    if (iface && !strcmp(iface, MPRIS)) {
        player_info pi; player_get(&pi);
        printf("avrcp: el parlante pide %s\n", mem);
        if (!strcmp(mem, "Play")) { if (pi.state == PL_PAUSED) player_toggle(); else if (pi.state == PL_STOPPED && pi.album >= 0) player_play_album(pi.album, PLAYER_FROM_START); }
        else if (!strcmp(mem, "Pause") || !strcmp(mem, "Stop")) { if (pi.state == PL_PLAYING) player_toggle(); }
        else if (!strcmp(mem, "PlayPause")) player_toggle();
        else if (!strcmp(mem, "Next")) player_next();
        else if (!strcmp(mem, "Previous")) player_prev();
        r = db.new_return(m);
    } else if (iface && !strcmp(iface, "org.freedesktop.DBus.Properties")) {
        snapshot s; take(&s);
        if (!strcmp(mem, "GetAll")) {
            r = db.new_return(m);
            DBusMessageIter it, dict;
            db.iter_init_append(r, &it);
            db.open(&it, T_ARRAY, "{sv}", &dict); add_all(&dict, &s); db.close(&it, &dict);
        } else if (!strcmp(mem, "Get")) {
            /* Get(interfaz, nombre) */
            DBusMessageIter a; const char *ifn = NULL, *name = NULL;
            if (db.iter_init(m, &a)) { db.get_basic(&a, &ifn); if (db.next(&a)) db.get_basic(&a, &name); }
            r = db.new_return(m);
            DBusMessageIter it; db.iter_init_append(r, &it);
            if (name && !strcmp(name, "PlaybackStatus")) var_str(&it, T_STRING, "s", status_str(&s));
            else if (name && !strcmp(name, "Position")) { DBusMessageIter v; int64_t p = (int64_t)s.pi.pos_ms * 1000; db.open(&it, T_VARIANT, "x", &v); db.append(&v, T_INT64, &p); db.close(&it, &v); }
            else if (name && !strcmp(name, "LoopStatus")) var_str(&it, T_STRING, "s", s.pi.repeat == REPEAT_ONE ? "Track" : s.pi.repeat == REPEAT_ALL ? "Playlist" : "None");
            else if (name && !strcmp(name, "Shuffle")) { DBusMessageIter v; dbus_bool_t b = s.pi.shuffle; db.open(&it, T_VARIANT, "b", &v); db.append(&v, T_BOOL, &b); db.close(&it, &v); }
            else if (name && !strcmp(name, "Metadata")) metadata_variant(&it, &s); else { db.unref(r); r = db.new_error(m, "org.freedesktop.DBus.Error.InvalidArgs", "propiedad desconocida"); }
        } else if (!strcmp(mem, "Set")) {
            DBusMessageIter a, v; const char *ifn = NULL, *name = NULL;
            if (db.iter_init(m, &a)) {
                db.get_basic(&a, &ifn); db.next(&a); db.get_basic(&a, &name); db.next(&a);
                db.recurse(&a, &v);
                if (name && !strcmp(name, "Shuffle") && db.arg_type(&v) == T_BOOL) { dbus_bool_t b; db.get_basic(&v, &b); player_set_shuffle(b); }
                else if (name && !strcmp(name, "LoopStatus") && db.arg_type(&v) == T_STRING) {
                    const char *ls; db.get_basic(&v, &ls);
                    player_set_repeat(!strcmp(ls, "Track") ? REPEAT_ONE : !strcmp(ls, "Playlist") ? REPEAT_ALL : REPEAT_OFF);
                }
            }
            r = db.new_return(m);
        }
    }
    if (!r) return NOT_YET_HANDLED;
    db.send(c, r, NULL);
    db.unref(r);
    return HANDLED;
}

static int register_player(void)
{
    DBusMessage *m = db.new_call("org.bluez", "/org/bluez/hci0", "org.bluez.Media1", "RegisterPlayer");
    if (!m) return -1;
    snapshot s; take(&s);
    DBusMessageIter it, dict; const char *path = PLAYER_PATH;
    db.iter_init_append(m, &it);
    db.append(&it, T_OBJPATH, &path);
    db.open(&it, T_ARRAY, "{sv}", &dict); add_all(&dict, &s); db.close(&it, &dict);
    DBusError err; db.error_init(&err);
    DBusMessage *r = db.send_block(conn, m, 3000, &err);
    db.unref(m);
    if (!r) {
        printf("avrcp: RegisterPlayer falló: %s\n", err.message ? err.message : "?");
        db.error_free(&err);
        return -1;
    }
    db.unref(r);
    prev = s;
    printf("avrcp: reproductor registrado en BlueZ\n");
    return 0;
}

static void *worker(void *arg)
{
    (void)arg;
    static const DBusObjectPathVTable vt = { NULL, on_message, NULL, NULL, NULL, NULL };
    int fails = 0;
    for (;;) {
        bt_status bs; bt_get(&bs);
        int bt_on = bs.state != BT_OFF && bs.state != BT_STARTING && bs.state != BT_FAILED;
        if (!bt_on) {                                   /* sin bluetoothd: el registro se pierde */
            registered = 0;
            if (conn) { db.conn_close(conn); db.conn_unref(conn); conn = NULL; }
            usleep(1000000);
            continue;
        }
        if (!conn) {
            DBusError err; db.error_init(&err);
            conn = db.bus_get_private(1 /* SYSTEM */, &err);
            if (!conn) {
                if (fails++ < 3) printf("avrcp: sin bus de sistema: %s\n", err.message ? err.message : "?");
                db.error_free(&err); usleep(3000000); continue;
            }
            db.register_path(conn, PLAYER_PATH, &vt, NULL);
        }
        if (!registered) {
            if (register_player() == 0) registered = 1;
            else { usleep(3000000); continue; }
        }
        db.read_write_dispatch(conn, 300);
        if (!registered) continue;
        snapshot s; take(&s);
        int meta = s.pi.album != prev.pi.album || s.pi.track != prev.pi.track || s.pi.dur != prev.pi.dur;
        int jump = s.pi.pos_ms < prev.pi.pos_ms - 500 || s.pi.pos_ms > prev.pi.pos_ms + 2000;   /* adelantar/atrasar */
        if (meta || jump || s.pi.state != prev.pi.state) { emit_changed(&s, meta); db.flush(conn); }
        prev = s;
    }
    return NULL;
}

void avrcp_init(void)
{
    if (load_dbus() != 0) return;
    db.threads_init();
    pthread_t th;
    if (pthread_create(&th, NULL, worker, NULL) == 0) pthread_detach(th);
}
