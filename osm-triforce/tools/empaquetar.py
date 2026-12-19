#!/usr/bin/env python3
"""Imagen de DIMM del menu para la Triforce (Type 1) a partir de build/menu.dol, como la del MAME de Triforce:

1. package_triforce_netboot.py (cdmn1/triforce-ikrg, artefacto v13) con su imagen de ejemplo como plantilla: cabecera
   de disco, FST con boot.id y nuestro DOL.
2. tf_type1.py (triforce-crazytaxi): apploader y boot.id de un juego Type 1 que arranca en la placa real.

Uso: python -I empaquetar.py build/menu.dol build/menu-base.bin
Carpeta de trabajo con esas herramientas: TRIFORCE_WORK (por defecto D:/mejoresGameCube; no se sube a GitHub porque
tf_type1 copia el apploader de un juego).
La imagen resultante no lleva juegos: tools/menu_data.py le anade la lista y las fotos.
"""
import os
import struct
import subprocess
import sys
from pathlib import Path

WORK = Path(os.environ.get("TRIFORCE_WORK", "D:/mejoresGameCube"))
PACKAGER = WORK / "ikrg" / "v13" / "package_triforce_netboot.py"
TEMPLATE = WORK / "pruebas" / "hello-v13.bin"
TYPE1 = WORK / "ikrg" / "tf_type1.py"


def main():
    dol, out = Path(sys.argv[1]), Path(sys.argv[2])
    tmp = out.with_suffix(".tmp.bin")
    subprocess.run([sys.executable, "-I", str(PACKAGER), str(TEMPLATE), str(tmp), "--dol", str(dol)],
                   check=True, stdout=subprocess.DEVNULL)
    img = tmp.read_bytes()
    tmp.unlink()
    keys = struct.unpack(">III", img[:12])
    assert keys == (0x4756534A, 0x38500000, 0x01000000), [hex(k) for k in keys]   # las de tf_main.c
    assert img.count(b"OSMTRIF1") == 1, "la marca de los datos del menu debe estar una vez en la imagen"
    out.write_bytes(img)
    subprocess.run([sys.executable, "-I", str(TYPE1), str(out)], check=True)
    print(f"{out}: {out.stat().st_size / 2**20:.1f} MiB")


if __name__ == "__main__":
    main()
