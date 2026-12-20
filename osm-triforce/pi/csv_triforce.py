#!/usr/bin/env python3
"""Deja romsinfo.csv de WiPi listo para el menu de Triforce.

- Activa (columna enabled = Yes) los Mario Kart Arcade GP 1 y 2 si ya tienen fila.
- Anade las filas del MAME 2003 y del F-Zero GX para Triforce (proyecto triforce-crazytaxi), F-Zero AX (y Monster
  Ride) y Virtua Striker 2002 y 4 Ver.2006 (no todas las versiones de WiPi traen fila para ellos). Si ya estan, pone
  el sistema y enabled y rellena las columnas vacias (con --force, todas).
- Copia sus fotos (carpeta imagenes/ junto a este script) a /boot/config/images, sin pisar otras.
- Avisa de los juegos sin fichero en /boot/roms y de los ficheros tf-*.bin.gz sin fila.

Edita las dos copias del CSV (/boot/config, que WiPi copia sobre la de la web al arrancar, y /var/www/html/csv),
linea a linea: el resto del fichero queda byte por byte igual. Copia de seguridad *.bak_osmtf la primera vez.

Uso en la Raspberry, como root:  python3 csv_triforce.py            # solo enseña lo que haria
                                 python3 csv_triforce.py --apply    # lo hace
"""
import csv
import os
import shutil
import sys

CSVS = ["/boot/config/romsinfo.csv", "/var/www/html/csv/romsinfo.csv"]
IMAGES = "/boot/config/images"
ROMS = "/boot/roms"
HERE = os.path.dirname(os.path.realpath(__file__))

STOCK = ["tf-mariokartarcadegp_SBKP.bin.gz", "tf-mariokartarcadegp2_SBNL.bin.gz"]

# System,romname,image,video,description,lcd_description,manufacturer,year,genre,rating,orientation,controls,
# enabled,favourite,openjvs,openffb,game_id,audit_name
NEW = [
    ["Sega Triforce", "tf-mame2003_triforce.bin.gz", "tf-mame2003.png", "", "MAME 2003 Triforce", "MAME 2003\\nTriforce",
     "triforce-crazytaxi", "2026", "Other", "Other - NR (Not Rated)", "Horizontal", "Digital (Stick)", "Yes", "No",
     "generic", "none", "MAME", "tf-mame2003_triforce.bin.gz"],
    ["Sega Triforce", "tf-fzerogx_triforce.bin.gz", "tf-fzerogx.png", "", "F-Zero GX Triforce", "F-Zero GX\\nTriforce",
     "Amusement Vision", "2003", "Driving", "Other - NR (Not Rated)", "Horizontal", "Analog (Driving)", "Yes", "No",
     "generic-driving", "generic-driving-no-ffb-support", "GFZE", "tf-fzerogx_triforce.bin.gz"],
    ["Sega Triforce", "tf-fzeroax_SBGG.bin.gz", "", "", "F-Zero AX", "F-Zero AX",
     "Sega / Amusement Vision", "2003", "Driving", "Other - NR (Not Rated)", "Horizontal", "Analog (Driving)", "Yes", "No",
     "generic", "none", "SBGG", "tf-fzeroax_SBGG.bin.gz"],
    ["Sega Triforce", "tf-fzeroax_monster_ride_SBHA.bin.gz", "", "", "F-Zero AX Monster Ride", "F-Zero AX\\nMonster Ride",
     "Sega / Amusement Vision", "2004", "Driving", "Other - NR (Not Rated)", "Horizontal", "Analog (Driving)", "Yes", "No",
     "generic", "none", "SBHA", "tf-fzeroax_monster_ride_SBHA.bin.gz"],
    ["Sega Triforce", "tf-virtuastriker2002_SBEY.bin.gz", "", "", "Virtua Striker 2002", "Virtua Striker\\n2002",
     "Sega", "2002", "Sports", "Other - NR (Not Rated)", "Horizontal", "Digital (Stick)", "Yes", "No",
     "generic", "none", "SBEY", "tf-virtuastriker2002_SBEY.bin.gz"],
    ["Sega Triforce", "tf-virtuastriker4ver2006_SBLK.bin.gz", "", "", "Virtua Striker 4 Ver.2006", "Virtua Striker 4\\nVer.2006",
     "Sega", "2006", "Sports", "Other - NR (Not Rated)", "Horizontal", "Digital (Stick)", "Yes", "No",
     "generic", "none", "SBLK", "tf-virtuastriker4ver2006_SBLK.bin.gz"],
]
SYSTEM, ENABLED = 0, 12


QUOTED = (0, 4, 5, 9, 11)   # como las filas de WiPi: "Sega Triforce",fichero,...,"descripcion","corta",...


def fmt(row):
    out = []
    for c, v in enumerate(row):
        if c in QUOTED or any(x in v for x in ',"\r\n'):
            v = '"' + v.replace('"', '""') + '"'
        out.append(v)
    return ",".join(out)


def edit(text, force):
    """(texto nuevo, cambios) para un CSV."""
    eol = "\r\n" if "\r\n" in text else "\n"
    lines = text.split(eol)
    changes = []
    found = set()
    wanted = {r[1]: r for r in NEW}
    for i, line in enumerate(lines):
        if not line.strip():
            continue
        try:
            row = next(csv.reader([line]))
        except (csv.Error, StopIteration):
            continue
        if len(row) < 18:
            continue
        name = row[1]
        new = list(row)
        if name in STOCK:
            new[ENABLED] = "Yes"
        elif name in wanted:
            found.add(name)
            for c, v in enumerate(wanted[name]):
                if force or c in (SYSTEM, ENABLED) or not new[c]:
                    new[c] = v
        else:
            continue
        if new != row:
            lines[i] = fmt(new)
            changes.append(f"cambia {name}")
    while lines and lines[-1] == "":
        lines.pop()
    for name, row in wanted.items():
        if name not in found:
            lines.append(fmt(row))
            changes.append(f"anade {name}")
    return eol.join(lines) + eol, changes


def main():
    apply = "--apply" in sys.argv
    force = "--force" in sys.argv
    for path in CSVS:
        if not os.path.isfile(path):
            print(f"{path}: no existe")
            continue
        with open(path, encoding="utf-8", newline="") as f:
            text = f.read()
        new, changes = edit(text, force)
        print(f"{path}: {', '.join(changes) or 'ya estaba'}")
        if apply and new != text:
            if not os.path.exists(path + ".bak_osmtf"):
                shutil.copy2(path, path + ".bak_osmtf")
            with open(path + ".tmp", "w", encoding="utf-8", newline="") as f:
                f.write(new)
            os.replace(path + ".tmp", path)
    for row in NEW:
        if not row[2]:
            continue
        src, dst = os.path.join(HERE, "imagenes", row[2]), os.path.join(IMAGES, row[2])
        if os.path.exists(dst):
            print(f"{dst}: ya esta")
        elif apply:
            os.makedirs(IMAGES, exist_ok=True)
            shutil.copy2(src, dst)
            print(f"{dst}: copiada")
        else:
            print(f"{dst}: se copiaria")
    if os.path.isdir(ROMS):
        names = STOCK + [r[1] for r in NEW]
        for n in names:
            if not os.path.isfile(os.path.join(ROMS, n)):
                print(f"sin fichero en {ROMS}: {n}")
        for f in sorted(os.listdir(ROMS)):
            if f.startswith("tf-") and f.endswith(".bin.gz") and f not in names:
                print(f"fichero de Triforce sin fila en el CSV: {f}")
    if not apply:
        print("(no se ha cambiado nada: anade --apply)")


if __name__ == "__main__":
    main()
