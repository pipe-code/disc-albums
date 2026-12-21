#ifndef DISC_ALBUMS_I18N_H
#define DISC_ALBUMS_I18N_H

typedef enum {
    S_SEARCHING, S_READING, S_VOLUME,
    S_EXIT_TITLE, S_EXIT_STOPPED, S_EXIT_PLAYING, S_CANCEL, S_EXIT,
    S_PLAYLIST_N, S_DISC_N, S_NO_LYRICS, S_SWIPE_BACK,
    S_OUT_TITLE, S_OUT_WIRED, S_OUT_WIRED_SHORT, S_BT_STARTING, S_BT_SEARCHING, S_BT_TAP, S_BT_PAIRING,
    S_BT_CONNECTING, S_BT_CONNECTED, S_BT_PAIRED, S_BT_ERR_PAIR, S_BT_ERR_CONNECT, S_BT_UNAVAILABLE,
    S_BT_NONE, S_BT_RESCAN,
    S_COUNT
} str_id;

void i18n_init(const char *settings_path);
const char *tr(str_id id);
int i18n_lang(void);   /* 0 = English, 1 = español */

#endif
