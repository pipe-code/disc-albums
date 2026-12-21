#ifndef DISC_ALBUMS_I18N_H
#define DISC_ALBUMS_I18N_H

typedef enum {
    S_SEARCHING, S_READING, S_VOLUME,
    S_EXIT_TITLE, S_EXIT_STOPPED, S_EXIT_PLAYING, S_CANCEL, S_EXIT,
    S_PLAYLIST_N, S_DISC_N, S_NO_LYRICS, S_SWIPE_BACK,
    S_COUNT
} str_id;

void i18n_init(const char *settings_path);
const char *tr(str_id id);
int i18n_lang(void);   /* 0 = English, 1 = español */

#endif
