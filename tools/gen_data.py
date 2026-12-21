"""Genera los datos del prototipo a partir de Inventario.md y los nombres de archivo.
No lee el contenido de ningún FLAC (no fuerza descargas de iCloud).
Uso: python3 gen_data.py <carpeta_musica> <salida>
"""
import os, re, sys, json, struct, subprocess, time, unicodedata, urllib.request, urllib.parse, urllib.error

MUSIC, OUT = sys.argv[1], sys.argv[2]
THUMB = 168
os.makedirs(f'{OUT}/covers', exist_ok=True); os.makedirs(f'{OUT}/tracks', exist_ok=True)
CACHE = f'{OUT}/_itunes'; os.makedirs(CACHE, exist_ok=True)

def norm(s):
    s = unicodedata.normalize('NFKD', s.lower())
    return re.sub(r'[^a-z0-9]', '', ''.join(c for c in s if not unicodedata.combining(c)))

def sortkey(album):
    a = re.sub(r'^(the|el|la|los|las)\s+', '', album.strip(), flags=re.I)
    a = unicodedata.normalize('NFKD', a.lower())
    return ''.join(c for c in a if not unicodedata.combining(c))

inv = open(f'{MUSIC}/Inventario.md', encoding='utf8').read().split('## Registro de cambios')[0]
albums = []; artist = None
for blk in re.split(r'(?m)^(?=#{3,4} )', inv):
    m = re.match(r'### (.+)', blk)
    if m and not blk.startswith('####'): artist = m.group(1).strip(); continue
    m = re.match(r'#### ✅ (.+?)(?: \((\d{4})\))?\s*$', blk.splitlines()[0]) if blk.startswith('####') else None
    if not m: continue
    folder = re.search(r'\*\*Carpeta:\*\* `([^`]+)`', blk).group(1)
    rows = []
    for l in blk.splitlines():
        c = [x.strip() for x in l.strip().strip('|').split('|')]
        if len(c) >= 4 and c[0].isdigit():
            dur = next(x for x in c[2:] if re.fullmatch(r'\d+:\d\d', x))
            rows.append((c[1], dur))
    albums.append(dict(album=m.group(1), year=m.group(2) or '', artist=artist, folder=folder, rows=rows))

def tracks_for(a):
    files = sorted(f for f in os.listdir(f"{MUSIC}/{a['folder']}") if f.endswith('.flac'))
    rows = list(a['rows']); out = []
    for f in files:
        m = re.match(r'(?:(\d+)-)?(\d+)\.\s', f); disc, trk = int(m.group(1) or 1), int(m.group(2))
        nf = norm(f[:-5].split(' - ', 1)[-1])
        cand = [r for r in rows if norm(r[0]) and norm(r[0]) in nf]
        r = max(cand, key=lambda r: len(norm(r[0]))) if cand else None
        if not r and rows:
            import difflib
            ft = norm(re.sub(r'^[\d-]+\.\s.*? - ', '', f[:-5]))
            r = max(rows, key=lambda r: difflib.SequenceMatcher(None, norm(r[0]), ft).ratio())
            if difflib.SequenceMatcher(None, norm(r[0]), ft).ratio() < 0.5: r = None
        if r: rows.remove(r); title, dur = r
        else: title, dur = re.sub(r'^[\d-]+\.\s.*? - ', '', f[:-5]), '0:00'; print('  sin coincidencia:', a['folder'], f)
        out.append((disc, trk, title, dur, f))
    return out

def itunes_get(url):
    req = urllib.request.Request(url, headers={'User-Agent': 'flac-tagger/1.0'})
    for wait in (3, 10, 30, 60):
        time.sleep(wait)
        try: return json.load(urllib.request.urlopen(req, timeout=20))['results']
        except urllib.error.HTTPError as e:
            if e.code != 429: raise
    return []

def pick(res, a):
    na, nal = norm(a['artist']), norm(re.sub(r'\(.*?\)', '', a['album']))
    best = None; bs = 0
    for r in res:
        if r.get('wrapperType') != 'collection': continue
        s = (3 if norm(r['artistName']) == na else 1 if na in norm(r['artistName']) or norm(r['artistName']) in na else 0)
        rn = norm(re.sub(r'\(.*?\)|\[.*?\]', '', r['collectionName']))
        import difflib
        ratio = difflib.SequenceMatcher(None, rn, nal).ratio()
        s += 4 if rn == nal else (3 * ratio if ratio > 0.6 else 0)
        s += -2 if r.get('collectionExplicitness') == 'cleaned' else 0.5 if r.get('collectionExplicitness') == 'explicit' else 0
        if s > bs: best, bs = r, s
    return best if bs >= 5 else None

def itunes_cover2(a):
    arts = itunes_get('https://itunes.apple.com/search?' + urllib.parse.urlencode({'term': a['artist'], 'entity': 'musicArtist', 'limit': 5}))
    na = norm(a['artist'])
    for ar in arts:
        if norm(ar['artistName']) == na:
            return pick(itunes_get(f"https://itunes.apple.com/lookup?id={ar['artistId']}&entity=album&limit=200"), a)
    return None

def itunes_cover(a):
    key = norm(a['folder']); p = f'{CACHE}/{key}.jpg'
    if os.path.exists(p): return p
    q = urllib.parse.urlencode({'term': f"{a['artist']} {re.sub(r'[(].*', '', a['album'])}", 'entity': 'album', 'limit': 50})
    best = pick(itunes_get(f'https://itunes.apple.com/search?{q}'), a) or itunes_cover2(a)
    if not best: return None
    url = best['artworkUrl100'].replace('100x100bb', '600x600bb')
    urllib.request.urlretrieve(url, p)
    return p

SQUASH = (84, 42, 21)   # anchos de las versiones "aplastadas" (disco visto de canto, girado sobre su eje vertical)

def write_bin(raw, dst, w, h):
    hdr = 4 | (w << 10) | (h << 21)   # LV_IMG_CF_TRUE_COLOR, w, h (formato .bin de LVGL 8)
    with open(dst, 'wb') as o: o.write(struct.pack('<I', hdr)); o.write(open(raw, 'rb').read())
    os.remove(raw)

def to_bin(src, dst, label=None):
    raw = dst + '.raw'
    if src:
        cmd = ['magick', src, '-resize', f'{THUMB}x{THUMB}^', '-gravity', 'center', '-extent', f'{THUMB}x{THUMB}']
    else:  # portada genérica con el nombre del álbum
        cmd = ['magick', '-size', f'{THUMB}x{THUMB}', 'gradient:#3a3a44-#16161c', '-gravity', 'center', '-fill', '#ddd',
               '-font', '/System/Library/Fonts/Supplemental/Arial.ttf', '-pointsize', '16', '-size', f'{THUMB-24}x', f'caption:{label}', '-composite']
    png = dst + '.png'
    subprocess.run(cmd + [png], check=True)
    subprocess.run(['magick', png, '-alpha', 'set', '-depth', '8', f'BGRA:{raw}'], check=True)
    write_bin(raw, dst, THUMB, THUMB)
    for hh in SQUASH:
        subprocess.run(['magick', png, '-resize', f'{hh}x{THUMB}!', '-alpha', 'set', '-depth', '8', f'BGRA:{raw}'], check=True)
        write_bin(raw, dst.replace('.bin', f'_s{hh}.bin'), hh, THUMB)
    os.remove(png)

albums.sort(key=lambda a: (sortkey(a['album']), sortkey(a['artist'])))
idx = []
for i, a in enumerate(albums):
    tr = tracks_for(a)
    with open(f'{OUT}/tracks/{i:03d}.tsv', 'w') as o:
        for t in tr: o.write('\t'.join(map(str, t)) + '\n')
    try: c = itunes_cover(a)
    except Exception as e: c = None; print('  iTunes error', a['folder'], e)
    if not c: print('  SIN PORTADA:', a['folder'])
    to_bin(c, f'{OUT}/covers/{i:03d}.bin', a['album'])
    idx.append('\t'.join([f'{i:03d}', a['album'], a['artist'], a['year'], a['folder'], str(len(tr))]))
open(f'{OUT}/albums.tsv', 'w').write('\n'.join(idx) + '\n')
print(len(idx), 'álbumes')
