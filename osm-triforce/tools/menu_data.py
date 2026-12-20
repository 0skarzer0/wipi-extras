#!/usr/bin/env python3
"""Datos del menu de Triforce: lo mismo que netdimm_menu.py (WiPi) y osm-fotos ponen en el menu de NAOMI, pero en
big-endian y al final de la imagen.

La imagen base (tools/empaquetar.py) lleva en sus datos la marca "OSMTRIF1" (tf_menu_slot de src/tf_main.c). Detras
de la marca se escriben, en big-endian, la posicion y el tamano del bloque de ajustes, que va al final de la imagen:

  bloque de ajustes (en la posicion cfg_off de la imagen):
    config_t (64 bytes, ver osm-fotos/netbootmenu/config.h), todos los enteros en big-endian
    juegos: por cada uno, nombre (128 bytes, UTF-8 con ceros), serie (4 bytes) e indice (big-endian)
    [fuente de reserva]
  fotos (en thumbs_offset): "THM1", numero, por juego <posicion, tamano, ancho, alto> y zlib(RGB565), todo en
    big-endian (formato de osm-fotos/netbootmenu/thumbs.h)

Las posiciones son de la imagen: la Triforce lee la DIMM con el mismo desplazamiento que el fichero.

Uso como programa (pruebas en Dolphin, con un romsinfo.csv y la carpeta de imagenes de WiPi):
  python -I menu_data.py base.bin salida.bin --csv romsinfo.csv --images carpeta [--system "Sega Triforce"]
"""
import argparse
import csv
import struct
import sys
import zlib
from pathlib import Path

MAGIC = b"OSMTRIF1"
SETTINGS_SIZE = 64
THUMB_SIZE = 256


def align(v, a=32):
    return (v + a - 1) & ~(a - 1)


def config_bytes(games_count, settings, thumbs_offset=0, fallback_len=0, games_len=0):
    """config_t en big-endian. settings: dict con las claves de netdimm_menu.py (valores por defecto como WiPi)."""
    s = dict(enable_analog=0, debug=0, boot_selection=0, region=0, use_filenames=0, disable_sound=0,
             joy1=(0x80, 0x80, 0x50, 0xB0, 0x50, 0xB0), joy2=(0x80, 0x80, 0x50, 0xB0, 0x50, 0xB0),
             force_players=0)
    s.update(settings or {})
    j1, j2 = s["joy1"], s["joy2"]
    cfg = struct.pack(
        ">IIIIIIIIBBBBBBBBBBBBIIII",
        SETTINGS_SIZE, games_count, s["enable_analog"], s["debug"], s["boot_selection"], s["region"],
        s["use_filenames"], s["disable_sound"],
        j1[0], j1[1], j2[0], j2[1], j1[2], j1[3], j1[4], j1[5], j2[2], j2[3], j2[4], j2[5],
        SETTINGS_SIZE + games_len if fallback_len else 0, fallback_len, s["force_players"], thumbs_offset)
    # Bytes 60-63 (libres en config_t): numero de este envio. El menu lo copia en los avisos que deja en la DIMM
    # (eleccion, ajustes) y la Pi solo hace caso de los que lo llevan (ver pi/triforce_menu.py).
    cfg += struct.pack(">I", s.get("nonce", 0) & 0xFFFFFFFF)
    return cfg + b"\0" * (SETTINGS_SIZE - len(cfg))


def games_bytes(games):
    out = b""
    for index, (name, serial, _image) in enumerate(games):
        n = name.encode("utf-8")[:127]
        out += n + b"\0" * (128 - len(n)) + (serial + b"    ")[:4] + struct.pack(">I", index)
    return out


def _rgb_rows_pillow(path):
    from PIL import Image
    img = Image.open(path)
    img.load()
    if img.mode in ("RGBA", "LA", "P"):
        img = img.convert("RGBA")
        back = Image.new("RGBA", img.size, (0, 0, 0, 255))
        back.alpha_composite(img)
        img = back
    img = img.convert("RGB")
    img.thumbnail((THUMB_SIZE, THUMB_SIZE), Image.LANCZOS)
    w, h = img.size
    rgb = img.tobytes()
    return w, h, [tuple(rgb[i:i + 3]) for i in range(0, len(rgb), 3)]


def _rgb_rows_plain(path):
    """Sin Pillow (PC de pruebas): lector de PNG de assets.py y reduccion por promedio de cajas."""
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from assets import read_png
    w, h, px = read_png(path)
    scale = max(w / THUMB_SIZE, h / THUMB_SIZE, 1.0)
    nw, nh = max(1, int(w / scale)), max(1, int(h / scale))
    out = []
    for y in range(nh):
        y0, y1 = int(y * scale), max(int(y * scale) + 1, int((y + 1) * scale))
        for x in range(nw):
            x0, x1 = int(x * scale), max(int(x * scale) + 1, int((x + 1) * scale))
            r = g = b = n = 0
            for yy in range(y0, min(y1, h)):
                for xx in range(x0, min(x1, w)):
                    pr, pg, pb, pa = px[yy * w + xx]
                    r += pr * pa // 255; g += pg * pa // 255; b += pb * pa // 255; n += 1
            out.append((r // n, g // n, b // n))
    return nw, nh, out


def thumb(path):
    """(ancho, alto, zlib(RGB565 big-endian)) de una imagen, reducida a 256x256 como maximo; None si no hay."""
    if not path or not Path(path).is_file():
        return None
    try:
        try:
            w, h, px = _rgb_rows_pillow(path)
        except ImportError:
            w, h, px = _rgb_rows_plain(path)
    except (Exception, SystemExit) as e:   # una foto rota no debe dejar el menu sin arrancar
        print(f"Fotos: no se pudo convertir {path}: {e}")
        return None
    raw = bytearray(w * h * 2)
    for i, (r, g, b) in enumerate(px):
        struct.pack_into(">H", raw, i * 2, ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3))
    return w, h, zlib.compress(bytes(raw), 9)


def thumbs_blob(thumbs, base):
    """Bloque de fotos en la posicion base de la imagen; thumbs: lista de (ancho, alto, datos) o None."""
    count = len(thumbs)
    header_len = 8 + 12 * count
    entries, data = b"", b""
    for t in thumbs:
        if t is None:
            entries += struct.pack(">IIHH", 0, 0, 0, 0)
            continue
        w, h, packed = t
        entries += struct.pack(">IIHH", base + header_len + len(data), len(packed), w, h)
        data += packed
        while len(data) & 3:
            data += b"\0"
    return b"THM1" + struct.pack(">I", count) + entries + data


def build(base, games, settings=None, thumbs=None, fallback_font=None):
    """Imagen completa: base + bloque de ajustes + fotos. games: lista de (nombre, serie de 4 bytes, imagen)."""
    base = bytearray(base)
    pos = base.find(MAGIC)
    if pos < 0 or base.find(MAGIC, pos + 1) >= 0:
        raise ValueError("la imagen no tiene la marca OSMTRIF1 una sola vez: no es el menu de Triforce")
    gl = games_bytes(games)
    font = fallback_font or b""
    cfg_off = align(len(base))
    cfg_len = SETTINGS_SIZE + len(gl) + len(font)
    thumbs_off = align(cfg_off + cfg_len) if thumbs else 0
    cfg = config_bytes(len(games), settings, thumbs_off, len(font), len(gl)) + gl + font
    struct.pack_into(">II", base, pos + 8, cfg_off, cfg_len)
    out = bytes(base) + b"\0" * (cfg_off - len(base)) + cfg
    if thumbs:
        out += b"\0" * (thumbs_off - len(out)) + thumbs_blob(thumbs, thumbs_off)
    # Suma de la imagen (tf_menu_slot[4..6]): tamano, CRC32 con esos 8 bytes a cero, y la posicion de la marca. El
    # menu la comprueba al arrancar: al encender, la DIMM conserva la imagen con bits cambiados (2026-12-21).
    out = bytearray(out) + bytes(-len(out) % 32)   # el menu lee la DIMM en bloques de 32
    struct.pack_into(">III", out, pos + 16, 0, 0, pos)
    struct.pack_into(">II", out, pos + 16, len(out), zlib.crc32(bytes(out)) & 0xFFFFFFFF)
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("base", type=Path)
    ap.add_argument("out", type=Path)
    ap.add_argument("--csv", type=Path, required=True, help="romsinfo.csv de WiPi")
    ap.add_argument("--images", type=Path, required=True, help="carpeta de imagenes de WiPi")
    ap.add_argument("--system", default="Sega Triforce", help="sistema (columna 0); 'todos' = sin filtrar")
    a = ap.parse_args()
    games = []
    with a.csv.open(newline="", encoding="utf-8", errors="replace") as f:
        for row in csv.reader(f):
            if len(row) < 17 or row[0] == "System":
                continue
            if a.system != "todos" and row[0] != a.system:
                continue
            name = row[4].replace("(", "").replace(")", "")
            games.append((name, row[16].encode()[:4], str(a.images / row[2]) if row[2] else None))
    games.sort(key=lambda g: g[0])
    thumbs = [thumb(g[2]) for g in games]
    a.out.write_bytes(build(a.base.read_bytes(), games, thumbs=thumbs))
    print(f"{a.out}: {len(games)} juegos, {sum(t is not None for t in thumbs)} con foto")


if __name__ == "__main__":
    main()
