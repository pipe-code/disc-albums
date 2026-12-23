# Disc Albums

[English](README.md) · **Español**

App de terceros para el **FiiO SNOWSKY DISC** (firmware V2.73 o superior) para navegar y reproducir tu música por álbumes.

<p align="center">
  <img src="docs/screenshots/es/01_carousel.png" width="200">
  <img src="docs/screenshots/es/04_tracks.png" width="200">
  <img src="docs/screenshots/es/05_player.png" width="200">
  <img src="docs/screenshots/es/06_lyrics.png" width="200">
</p>

## Funciones

- **Carrusel de portadas**: el álbum seleccionado al centro y los demás apilados a los lados como discos vistos de canto. Orden alfabético, arrastre con inercia; tocar un disco salta a él.
- **Filtro**: desliza hacia abajo en el carrusel para ver solo un artista o un género (de la etiqueta `GENRE`). Toca la pastilla de arriba para quitarlo.
- **Lista de canciones**: los títulos del álbum, o título y artista en las playlists. Los álbumes dobles se separan por disco. La primera fila, **Reproducción aleatoria**, empieza el álbum en orden aleatorio.
- **Playlists**: los `.m3u8` de `Music/Playlists` aparecen como discos al principio del carrusel, con la imagen `.jpg` del mismo nombre como portada.
- **Reproductor con tres vistas** (deslizar de lado):
  1. controles, barra de progreso, título y artista sobre la portada girando, oscurecida;
  2. **letra sincronizada** de la etiqueta `LYRICS` (formato LRC), con la línea actual resaltada;
  3. solo la portada girando, a la resolución completa de la pantalla.
- **Aleatorio y repetir**: botones a los lados de los controles del reproductor. Repetir pasa por apagado, álbum y canción. Ambos se recuerdan.
- **Salida Bluetooth**: toca la pastilla de salida en el reproductor para elegir audífonos con cable o un parlante/audífonos Bluetooth. Solo se conecta al dispositivo que tocas, nunca solo. SBC a 44,1 kHz (SBC XQ si el dispositivo lo admite), con su propio volumen. El parlante muestra el título, el artista y el álbum, y sus botones de reproducir/pausa/siguiente/anterior controlan el Disc (AVRCP).
- **Ecualizador**: usa el perfil de ecualización personalizado que dejes activo en los ajustes del Disc (bandas y ganancia master), por cable y por Bluetooth. Para cambiarlo, sal de la app, elige otro perfil y vuelve a abrirla. Los perfiles de fábrica todavía no se aplican.
- **Batería y brillo**: el nivel de batería aparece arriba del carrusel, ya que la app tapa la cortina del Disc. Toca el sol para cambiar el brillo de la pantalla.
- **Botones físicos** como en el reproductor original: Vol ± (toque = volumen; mantener = canción siguiente/anterior), Play (pausa; mantener = siguiente canción), encendido = apagar pantalla.
- **Pantalla de bloqueo** con el GIF elegido en la configuración del Disc; se vuelve deslizando.
- **Gesto atrás** desde el borde izquierdo (reproductor → lista → carrusel → confirmación para salir).
- **Inglés y español**, según el idioma del sistema del Disc.

El audio se decodifica con el decodificador del propio Disc (`libfiio_decoder`) y sale al DAC a la frecuencia original de cada archivo, sin remuestreo. El volumen usa la atenuación del propio DAC, con el mismo máximo que el reproductor original.

<p align="center">
  <img src="docs/screenshots/es/03_playlist_tracks.png" width="200">
  <img src="docs/screenshots/es/09_filter.png" width="200">
  <img src="docs/screenshots/es/07_disc.png" width="200">
  <img src="docs/screenshots/es/10_brightness.png" width="200">
</p>

## Instalar en el Disc

1. Descarga `disc-albums-<versión>.zip` de [Releases](../../releases) y descomprímelo en la **raíz de la microSD** (crea `apps/disc_albums/`).
2. En el Disc: **Browse files → apps → disc_albums → app.json → Install**.
3. Abre **Disc Albums** desde el inicio. La primera vez lee la biblioteca (`Music/` de la tarjeta) y guarda una caché junto a la app; después solo lee los álbumes nuevos o modificados.

Requisitos de la biblioteca: archivos **FLAC** con etiquetas (ALBUM, ARTIST/ALBUMARTIST, TITLE, TRACKNUMBER, DISCNUMBER) y portada incrustada; una carpeta por álbum.

Para forzar un idioma, agrega `lang=es` o `lang=en` en `apps/disc_albums/cache/settings.txt`.

> Las apps de terceros corren con privilegios de sistema. Esta app solo lee la tarjeta y la configuración del Disc (nunca las modifica) y escribe su caché, su configuración y un `log.txt` dentro de su propia carpeta.

## Compilar

### Para el Disc
Necesitas Docker (en Mac sirve OrbStack o Docker Desktop):

```sh
device/build.sh
```

El script crea una imagen Debian 10 (amd64), clona el [SDK oficial de FiiO](https://github.com/GoldMinerFangFish/snowsky_disc_third_party_application) en un volumen de Docker y compila con su toolchain MIPS. El paquete queda en `device/build/tfcard/apps/disc_albums`.

Las versiones publicadas las compila GitHub Actions (`.github/workflows/release.yml`) con `device/ci-build.sh`, usando una versión fija del SDK. Para publicar una versión: `git tag v1.0.0 && git push origin v1.0.0`.

### Simulador (Mac)
Ventana redonda de 360×360 con SDL2; el ratón hace de pantalla táctil y la reproducción es simulada (no suena).

```sh
brew install sdl2 freetype
git clone --depth 1 https://github.com/GoldMinerFangFish/snowsky_disc_third_party_application sdk
cd sim && make
DISC_LANG=es ./disc_albums --scan "/ruta/a/tu/Music" cache --music "/ruta/a/tu/Music"
```

Teclas: ←/→ álbum, Enter abrir, Esc volver, Espacio play/pausa, `+`/`-` volumen, `.`/`,` siguiente/anterior, P botón de encendido, S captura.

## Estructura

- `src/` — la app (C + LVGL 8.4), compartida entre el Disc y el simulador: escáner de la biblioteca, carrusel, lista, reproductor, letras, pantalla de bloqueo, traducciones.
- `device/` — arranque en el Disc (framebuffer, táctil, botones), motor de audio y empaquetado.
- `sim/` — simulador para Mac.
- `tools/gen_data.py` — generador de datos de prueba para el simulador.

## Licencia

[MIT](LICENSE). Hecho con el SDK de terceros del SNOWSKY DISC de FiiO, LVGL y FreeType. Sin relación con FiiO.
