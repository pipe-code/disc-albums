# Disc Albums

**English** · [Español](README.es.md)

A third-party app for the **FiiO SNOWSKY DISC** (firmware V2.73 or later) to browse and play your music by album.

<p align="center">
  <img src="docs/screenshots/en/01_carousel.png" width="200">
  <img src="docs/screenshots/en/04_tracks.png" width="200">
  <img src="docs/screenshots/en/05_player.png" width="200">
  <img src="docs/screenshots/en/06_lyrics.png" width="200">
</p>

## Features

- **Cover carousel** — the selected album in the center, the rest stacked on both sides like discs seen edge-on. Alphabetical order, drag with inertia, tap a disc to jump to it.
- **Filter** — swipe down on the carousel to show only one artist or genre (from the `GENRE` tag). Tap the pill at the top to clear it.
- **Track list** — song titles of the album, or title and artist for playlists. Double albums are split by disc. The first row, **Shuffle play**, starts the album in random order.
- **Playlists** — `.m3u8` files in `Music/Playlists` appear as discs at the start of the carousel, using a same-name `.jpg` as cover.
- **Player with three views** (swipe sideways):
  1. controls, progress bar, title and artist over the spinning, dimmed cover;
  2. **synced lyrics** from the `LYRICS` tag (LRC format), with the current line highlighted;
  3. just the spinning cover, at full screen resolution.
- **Shuffle and repeat** — buttons on both sides of the player controls. Repeat cycles through off, album and song. Both are remembered.
- **Bluetooth output** — tap the output pill on the player to pick wired headphones or a Bluetooth speaker/headphones. It only connects to the device you tap, never on its own. SBC at 44.1 kHz (SBC XQ when supported), with its own volume. The speaker shows the song title, artist and album, and its play/pause/next/previous buttons control the Disc (AVRCP).
- **Equalizer** — uses the custom EQ profile you set as active in the Disc settings (bands and master gain), over wired and Bluetooth. To change it, exit the app, pick another profile and reopen. The built-in presets are not applied yet.
- **Battery and brightness** — the battery level sits at the top of the carousel, since the app covers the Disc's own pull-down. Tap the sun to change the screen brightness.
- **Hardware buttons** like the stock player: Vol ± (press = volume; hold = next/previous song), Play (pause; hold = next song), Power = screen off.
- **Lock screen** with the GIF chosen in the Disc settings; swipe to return.
- **Back gesture** from the left edge (player → list → carousel → exit confirmation).
- **English and Spanish**, following the Disc system language.

Audio is decoded with the Disc's own decoder (`libfiio_decoder`) and sent to the DAC at each file's native sample rate, without resampling. Volume uses the DAC's hardware attenuation, with the same maximum as the stock player.

<p align="center">
  <img src="docs/screenshots/en/03_playlist_tracks.png" width="200">
  <img src="docs/screenshots/en/09_filter.png" width="200">
  <img src="docs/screenshots/en/07_disc.png" width="200">
  <img src="docs/screenshots/en/10_brightness.png" width="200">
</p>

## Install on the Disc

1. Download `disc-albums-<version>.zip` from [Releases](../../releases) and unzip it at the **root of the microSD card** (it creates `apps/disc_albums/`).
2. On the Disc: **Browse files → apps → disc_albums → app.json → Install**.
3. Open **Disc Albums** from the home screen. The first launch reads the library (`Music/` on the card) and stores a cache next to the app; later launches only read new or changed albums.

Library requirements: **FLAC** files with tags (ALBUM, ARTIST/ALBUMARTIST, TITLE, TRACKNUMBER, DISCNUMBER) and an embedded cover, one folder per album.

To force a language, add `lang=en` or `lang=es` to `apps/disc_albums/cache/settings.txt`.

> Third-party apps run with system privileges. This app only reads the card and the Disc settings (never modifies them) and writes its cache, its settings and a `log.txt` inside its own folder.

## Build

### For the Disc
You need Docker (on a Mac, OrbStack or Docker Desktop):

```sh
device/build.sh
```

The script builds a Debian 10 (amd64) image, clones the [official FiiO SDK](https://github.com/GoldMinerFangFish/snowsky_disc_third_party_application) into a Docker volume and compiles with its MIPS toolchain. The package ends up in `device/build/tfcard/apps/disc_albums`.

Releases are built by GitHub Actions (`.github/workflows/release.yml`) with `device/ci-build.sh`, against a pinned SDK commit. To publish a version: `git tag v1.0.0 && git push origin v1.0.0`.

### Simulator (Mac)
A round 360×360 SDL2 window; the mouse acts as the touchscreen and playback is simulated (no sound).

```sh
brew install sdl2 freetype
git clone --depth 1 https://github.com/GoldMinerFangFish/snowsky_disc_third_party_application sdk
cd sim && make
./disc_albums --scan "/path/to/your/Music" cache --music "/path/to/your/Music"
```

Keys: ←/→ album, Enter open, Esc back, Space play/pause, `+`/`-` volume, `.`/`,` next/previous, P power button, S screenshot. Set `DISC_LANG=es` for Spanish.

## Project layout

- `src/` — the app (C + LVGL 8.4), shared by the Disc and the simulator: library scanner, carousel, track list, player screen, lyrics, lock screen, translations.
- `device/` — Disc startup (framebuffer, touch, buttons), audio engine and packaging.
- `sim/` — Mac simulator.
- `tools/gen_data.py` — test-data generator for the simulator.

## License

[MIT](LICENSE). Built with the FiiO SNOWSKY DISC third-party SDK, LVGL and FreeType. Not affiliated with FiiO.
