#!/usr/bin/env python3
"""Web de WiPi (dimms.php): ofrece "On-Screen Menu" como juego por defecto también en las DIMM "Sega Triforce".

WiPi solo pone esa opción si el tipo contiene "Sega Naomi". El resto ya sirve tal cual para la Triforce:
updatedimms.php guarda "menu", singleboot.py lanza menulauncher.py al arrancar la Pi, y netdimm_menu (con
patch_netdimm_menu.py) atiende la Triforce con triforce_menu.py.

Idempotente; se deshace con --undo.
Uso: sudo python3 patch_dimms_php.py /var/www/html/dimms.php [--undo]
"""
import sys

OLD = "if (strpos($row[2], 'Sega Naomi') !== false){\n"
NEW = "if (strpos($row[2], 'Sega Naomi') !== false || $row[2] == 'Sega Triforce'){ /* wipi-extras osm-triforce */\n"


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    if len(args) != 1:
        print(__doc__)
        return 2
    path = args[0]
    text = open(path, encoding="utf-8").read()
    undo = "--undo" in sys.argv
    src, dst = (NEW, OLD) if undo else (OLD, NEW)
    if text.count(dst) == 1 and text.count(src) == 0:
        print(f"{path}: ya estaba {'sin parche' if undo else 'parcheado'}")
        return 0
    if text.count(src) != 1:
        print(f"{path}: no encuentro la línea esperada; no toco nada")
        return 1
    new = text.replace(src, dst)
    with open(path, "w", encoding="utf-8") as f:
        f.write(new)
    print(f"{path}: {'parche quitado' if undo else 'On-Screen Menu también para Sega Triforce'}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
