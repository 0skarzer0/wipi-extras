#!/usr/bin/env python3
"""Recursos del menu para la Triforce, con los mismos nombres que les da el Makefile de libnaomi en NAOMI.

Uso: python3 assets.py <carpeta de osm-fotos/netbootmenu> <carpeta de salida>

Escribe en la salida:
- assets.S: la fuente (dejavusans.ttf) y los sonidos (*.raw) con .incbin, y los punteros y tamanos que espera main.c
  (dejavusans_ttf_data/_len, scroll_raw_data/_len...).
- *.be: los sonidos pasados de 16 bits little-endian (NAOMI) a big-endian (Triforce).
- sprites.c: up/dn/cursor.png en ARGB1555 big-endian (up_png_data/_width/_height...), como img2c --mode RGBA1555.

Sin dependencias: lee los PNG con zlib (8 bits por canal, RGB/RGBA/paleta/gris, sin entrelazado).
"""
import struct
import sys
import zlib
from pathlib import Path


def read_png(path):
    data = Path(path).read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat, plte, trns = 8, b"", None, None
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", body)
        elif kind == b"PLTE":
            plte = body
        elif kind == b"tRNS":
            trns = body
        elif kind == b"IDAT":
            idat += body
    if depth != 8 or inter != 0:
        raise SystemExit(f"{path}: PNG no soportado (profundidad {depth}, entrelazado {inter})")
    chans = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[ctype]
    raw = zlib.decompress(idat)
    stride = w * chans
    rows, prev, p = [], bytearray(stride), 0
    for _ in range(h):
        f = raw[p]
        line = bytearray(raw[p + 1:p + 1 + stride])
        p += 1 + stride
        for i in range(stride):
            a = line[i - chans] if i >= chans else 0
            b = prev[i]
            c = prev[i - chans] if i >= chans else 0
            if f == 1:
                line[i] = (line[i] + a) & 255
            elif f == 2:
                line[i] = (line[i] + b) & 255
            elif f == 3:
                line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        rows.append(line)
        prev = line
    px = []
    for line in rows:
        for x in range(w):
            q = line[x * chans:(x + 1) * chans]
            if ctype == 6:
                px.append(tuple(q))
            elif ctype == 2:
                px.append((q[0], q[1], q[2], 255))
            elif ctype == 4:
                px.append((q[0], q[0], q[0], q[1]))
            elif ctype == 0:
                px.append((q[0], q[0], q[0], 255))
            else:
                i = q[0]
                a = trns[i] if trns and i < len(trns) else 255
                px.append((plte[3 * i], plte[3 * i + 1], plte[3 * i + 2], a))
    return w, h, px


def argb1555(r, g, b, a):
    return (0x8000 if a >= 128 else 0) | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3)


def main():
    src, out = Path(sys.argv[1]), Path(sys.argv[2])
    out.mkdir(parents=True, exist_ok=True)

    # sprites: textura cuadrada (lado = el mayor, multiplo de 4 para GX), rellena de transparente
    c = ["/* generado por tools/assets.py a partir de los PNG de osm-fotos/netbootmenu */", "#include <stdint.h>"]
    for name, sym in (("up.png", "up_png"), ("dn.png", "dn_png"), ("cursor.png", "cursor_png")):
        w, h, px = read_png(src / name)
        side = (max(w, h) + 3) & ~3
        vals = []
        for y in range(side):
            for x in range(side):
                vals.append(argb1555(*px[y * w + x]) if x < w and y < h else 0)
        c.append(f"static const uint16_t {sym}_arr[{side * side}] __attribute__((aligned(32))) = {{")
        for i in range(0, len(vals), 16):
            c.append("    " + ", ".join(f"0x{v:04x}" for v in vals[i:i + 16]) + ",")
        c.append("};")
        c.append(f"void *{sym}_data = (void *){sym}_arr;")
        c.append(f"unsigned int {sym}_width = {side};")
        c.append(f"unsigned int {sym}_height = {side};")
        print(f"{name}: {w}x{h} -> {side}x{side}")
    (out / "sprites.c").write_text("\n".join(c) + "\n", encoding="ascii")

    # sonidos a big-endian
    for name in ("scroll.raw", "check.raw", "change.raw"):
        d = (src / name).read_bytes()
        n = len(d) // 2
        be = struct.pack(f">{n}h", *struct.unpack(f"<{n}h", d[:n * 2]))
        (out / (name + ".be")).write_bytes(be)

    # incbin (nombres sueltos: se ensambla con -I <salida>)
    (out / "dejavusans.ttf").write_bytes((src / "dejavusans.ttf").read_bytes())
    s = ["/* generado por tools/assets.py */"]
    files = (("dejavusans_ttf", "dejavusans.ttf"), ("scroll_raw", "scroll.raw.be"),
             ("check_raw", "check.raw.be"), ("change_raw", "change.raw.be"))
    for sym, name in files:
        size = (out / name).stat().st_size
        s += [
            "    .section .rodata",
            "    .balign 32",
            f"{sym}_bin:",
            f'    .incbin "{name}"',
            "    .section .data",
            "    .balign 4",
            f"    .globl {sym}_data",
            f"{sym}_data: .long {sym}_bin",
            f"    .globl {sym}_len",
            f"{sym}_len: .long {size}",
        ]
    (out / "assets.S").write_text("\n".join(s) + "\n", encoding="ascii")


if __name__ == "__main__":
    main()
