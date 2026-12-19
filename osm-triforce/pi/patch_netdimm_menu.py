#!/usr/bin/env python3
"""Hace que netdimm_menu.py (WiPi) pase a triforce_menu.py cuando la DIMM esta marcada como "Sega Triforce" en
dimms.csv. Con las NAOMI no cambia nada. Es idempotente y se deshace con --undo (quita solo su bloque, para no
pisar otros parches como los de osm-fotos o initiald-cards).

Uso: sudo python3 patch_netdimm_menu.py /sbin/piforce/dm_netboot/scripts/netdimm_menu.py [--undo]
"""
import os
import sys

BEGIN = "    # wipi-extras osm-triforce: inicio\n"
END = "    # wipi-extras osm-triforce: fin\n"
ANCHOR = "    args = parser.parse_args()\n"
BLOCK = BEGIN + """\
    try:
        with open('/var/www/html/csv/dimms.csv', newline='') as _fp:
            _types = {r[1]: r[2] for r in csv.reader(_fp) if len(r) > 2}
        _tf = os.path.join(os.path.dirname(os.path.realpath(__file__)), 'triforce_menu.py')
        if 'Triforce' in _types.get(args.ip, '') and os.path.isfile(_tf):
            os.execv(sys.executable, [sys.executable, _tf] + sys.argv[1:])
    except OSError:
        pass
""" + END


def main():
    path = sys.argv[1]
    undo = "--undo" in sys.argv
    with open(path, newline="") as f:   # deja los finales de linea como estan
        s = f.read()
    present = BEGIN in s
    if undo:
        if not present:
            print("no estaba parcheado")
            return 0
        a = s.index(BEGIN)
        b = s.index(END) + len(END)
        s = s[:a] + s[b:]
    else:
        if present:
            print("ya estaba parcheado")
            return 0
        if s.count(ANCHOR) != 1 or "import csv" not in s:
            print("no encuentro donde parchear; no toco nada")
            return 1
        s = s.replace(ANCHOR, ANCHOR + BLOCK)
    with open(path + ".tmp", "w", newline="") as f:
        f.write(s)
    os.replace(path + ".tmp", path)
    print("deshecho" if undo else "parcheado")
    return 0


if __name__ == "__main__":
    sys.exit(main())
