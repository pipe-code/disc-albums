/* Simulador para Mac: ventana SDL de 360×360 (escalada), con máscara redonda como la pantalla del Disc.
 * Ratón = pantalla táctil. Teclas: ←/→ cambia de álbum, Enter abre, Esc vuelve, S guarda captura. */
#include "../src/app.h"
#include "../src/player.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ZOOM 2

static uint32_t fb[SCREEN_SIZE * SCREEN_SIZE];
static int dirty = 1;
static int mouse_x, mouse_y, mouse_down;
static int sim_screen_off;   /* tecla P: simula el botón de encendido */

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *a, lv_color_t *px)
{
    for (int y = a->y1; y <= a->y2; y++) {
        memcpy(&fb[y * SCREEN_SIZE + a->x1], px, (a->x2 - a->x1 + 1) * 4);
        px += a->x2 - a->x1 + 1;
    }
    dirty = 1;
    lv_disp_flush_ready(drv);
}

static void mouse_cb(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    data->point.x = mouse_x;
    data->point.y = mouse_y;
    data->state = mouse_down && !sim_screen_off ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    app_touch_filter(data, 0);
}

static void save_png(const char *path)
{
    /* PPM simple: se convierte a PNG fuera si hace falta */
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_SIZE, SCREEN_SIZE);
    for (int i = 0; i < SCREEN_SIZE * SCREEN_SIZE; i++) {
        int x = i % SCREEN_SIZE - SCREEN_SIZE / 2, y = i / SCREEN_SIZE - SCREEN_SIZE / 2;
        uint32_t c = (sim_screen_off || x * x + y * y > (SCREEN_SIZE / 2) * (SCREEN_SIZE / 2)) ? 0 : fb[i];
        unsigned char rgb[3] = { (c >> 16) & 255, (c >> 8) & 255, c & 255 };
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    printf("captura: %s\n", path);
}

int main(int argc, char **argv)
{
    const char *data = argc > 1 ? argv[1] : "data";
    /* --scan <carpeta de música> <caché>: lee la tarjeta como lo hará el Disc */
    const char *scan_music = NULL, *scan_cache = NULL;
    for (int i = 1; i < argc - 2; i++) if (!strcmp(argv[i], "--scan")) { scan_music = argv[i + 1]; scan_cache = argv[i + 2]; }
    /* modo guion para pruebas automáticas: --script "acción;acción;..." */
    const char *script = NULL;
    for (int i = 1; i < argc - 1; i++) if (!strcmp(argv[i], "--script")) script = argv[i + 1];
    if (argc > 1 && argv[1][0] == '-') data = "data";

    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window *win = SDL_CreateWindow("Disc Álbumes (simulador)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       SCREEN_SIZE * ZOOM, SCREEN_SIZE * ZOOM, script ? SDL_WINDOW_HIDDEN : 0);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, SCREEN_SIZE, SCREEN_SIZE);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");

    /* máscara redonda (bisel del Disc) */
    static uint32_t mask_px[SCREEN_SIZE * ZOOM * SCREEN_SIZE * ZOOM];
    int R = SCREEN_SIZE * ZOOM / 2;
    for (int y = 0; y < 2 * R; y++)
        for (int x = 0; x < 2 * R; x++) {
            float dx = x - R + 0.5f, dy = y - R + 0.5f, d = SDL_sqrtf(dx * dx + dy * dy);
            float a = d < R - 1 ? 0 : d > R ? 1 : d - (R - 1);
            mask_px[y * 2 * R + x] = ((uint32_t)(a * 255) << 24) | 0x101012;
        }
    SDL_Texture *mask = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, 2 * R, 2 * R);
    SDL_UpdateTexture(mask, NULL, mask_px, 2 * R * 4);
    SDL_SetTextureBlendMode(mask, SDL_BLENDMODE_BLEND);

    lv_init();
    static lv_color_t buf[SCREEN_SIZE * SCREEN_SIZE];
    static lv_disp_draw_buf_t db;
    lv_disp_draw_buf_init(&db, buf, NULL, SCREEN_SIZE * SCREEN_SIZE);
    static lv_disp_drv_t dd;
    lv_disp_drv_init(&dd);
    dd.hor_res = dd.ver_res = SCREEN_SIZE;
    dd.flush_cb = flush_cb;
    dd.draw_buf = &db;
    lv_disp_drv_register(&dd);
    static lv_indev_drv_t id;
    lv_indev_drv_init(&id);
    id.type = LV_INDEV_TYPE_POINTER;
    id.read_cb = mouse_cb;
    lv_indev_drv_register(&id);

    /* --music <carpeta>: de dónde leer las letras en el simulador (p. ej. la tarjeta) */
    for (int i = 1; i < argc - 1; i++) if (!strcmp(argv[i], "--music")) snprintf(app_music_root, sizeof app_music_root, "%s", argv[i + 1]);
    if (scan_music) app_create_scanning(scan_music, scan_cache);
    else app_create(data);

    uint32_t prev = SDL_GetTicks(), wait_until = 0;
    int running = 1, frames = 0;
    uint32_t fps_t = prev, busy = 0;
    char scbuf[4096]; char *sc = NULL;
    if (script) { snprintf(scbuf, sizeof scbuf, "%s", script); sc = scbuf; }
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) running = 0;
            else if (ev.type == SDL_MOUSEMOTION) { mouse_x = ev.motion.x / ZOOM; mouse_y = ev.motion.y / ZOOM; }
            else if (ev.type == SDL_MOUSEBUTTONDOWN) { mouse_down = 1; mouse_x = ev.button.x / ZOOM; mouse_y = ev.button.y / ZOOM; }
            else if (ev.type == SDL_MOUSEBUTTONUP) mouse_down = 0;
            else if (ev.type == SDL_KEYDOWN) {
                switch (ev.key.keysym.sym) {
                case SDLK_LEFT: if (tracklist_is_open()) tracklist_back(); else coverflow_step(-1); break;
                case SDLK_RIGHT: if (!tracklist_is_open()) coverflow_step(1); break;
                case SDLK_RETURN: if (!tracklist_is_open()) coverflow_activate(); break;
                case SDLK_ESCAPE: tracklist_back(); break;
                case SDLK_s: save_png("captura.ppm"); break;
                case SDLK_SPACE: app_play_key(); break;
                case SDLK_p:
                    if (!sim_screen_off) { lock_activate(); sim_screen_off = 1; } else { sim_screen_off = 0; lock_wake(); }
                    dirty = 1; break;
                case SDLK_EQUALS: case SDLK_PLUS: app_volume_step(2); break;
                case SDLK_MINUS: app_volume_step(-2); break;
                case SDLK_PERIOD: player_next(); break;
                case SDLK_COMMA: player_prev(); break;
                }
            }
        }
        /* guion: "down:x,y" "move:x,y" "up" "wait:ms" "key:up|down|enter|esc" "shot:archivo" "quit" */
        uint32_t now = SDL_GetTicks();
        while (sc && *sc && now >= wait_until) {
            char *end = strchr(sc, ';'); if (end) *end = 0;
            int a, b;
            if (sscanf(sc, "down:%d,%d", &a, &b) == 2) { mouse_x = a; mouse_y = b; mouse_down = 1; }
            else if (sscanf(sc, "move:%d,%d", &a, &b) == 2) { mouse_x = a; mouse_y = b; }
            else if (!strcmp(sc, "up")) mouse_down = 0;
            else if (sscanf(sc, "wait:%d", &a) == 1) wait_until = now + a;
            else if (!strcmp(sc, "key:down")) coverflow_step(1);
            else if (!strcmp(sc, "key:up")) coverflow_step(-1);
            else if (!strcmp(sc, "key:enter")) coverflow_activate();
            else if (!strcmp(sc, "key:esc")) tracklist_back();
            else if (!strncmp(sc, "shot:", 5)) save_png(sc + 5);
            else if (!strcmp(sc, "key:play")) app_play_key();
            else if (!strcmp(sc, "key:power")) { if (!sim_screen_off) { lock_activate(); sim_screen_off = 1; } else { sim_screen_off = 0; lock_wake(); } dirty = 1; }
            else if (!strcmp(sc, "key:vol+")) app_volume_step(5);
            else if (!strcmp(sc, "quit")) running = 0;
            sc = end ? end + 1 : NULL;
            if (wait_until > now) break;
        }
        if (sc && !*sc) sc = NULL;
        if (app_exit_requested()) { printf("salir de la app\n"); running = 0; }

        uint32_t t0 = SDL_GetTicks();
        lv_tick_inc(t0 - prev);
        prev = t0;
        lv_timer_handler();
        busy += SDL_GetTicks() - t0;
        if (dirty) {
            static uint32_t black[SCREEN_SIZE * SCREEN_SIZE];
            SDL_UpdateTexture(tex, NULL, sim_screen_off ? black : fb, SCREEN_SIZE * 4);
            SDL_RenderClear(ren);
            SDL_RenderCopy(ren, tex, NULL, NULL);
            SDL_RenderCopy(ren, mask, NULL, NULL);
            SDL_RenderPresent(ren);
            dirty = 0;
            frames++;
        }
        if (SDL_GetTicks() - fps_t >= 5000 && getenv("DISC_FPS")) {
            printf("fps %.1f, cpu LVGL %.0f%%\n", frames / 5.0, busy / 50.0);
            frames = 0; busy = 0; fps_t = SDL_GetTicks();
        }
        SDL_Delay(4);
    }
    SDL_Quit();
    return 0;
}
