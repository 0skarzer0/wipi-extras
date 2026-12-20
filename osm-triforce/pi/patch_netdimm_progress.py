#!/usr/bin/env python3
"""Barra de carga del menu de Triforce: hace que netdimm.py (WiPi) escriba el % del envio en la DIMM.

En la Triforce el menu no recibe mensajes de la Pi (la NetDIMM no recoge sus respuestas), y mientras wipiloader
manda el juego la conexion con la NetDIMM es suya: una segunda conexion estorbaria al envio. Este parche anade, en
__upload_file, un paquete mas de subida por cada 1 %: "TFPR" + numero del envio + % en big-endian, en la zona que
lee el menu. Solo lo hace si triforce_menu.py ha dejado /run/tfmenu_progress_IP (zona y numero, en hexadecimal) y la
zona queda por encima del juego; si no, netdimm.py hace exactamente lo de siempre. Con las NAOMI no cambia nada.

Idempotente; se deshace con --undo (quita solo sus bloques).
Uso: sudo python3 patch_netdimm_progress.py /sbin/piforce/dm_netboot/netdimm/netdimm.py [--undo]
"""
import os
import sys

TAG = "# wipi-extras osm-triforce progreso"
ANCHOR1 = '        progressfile = open(progressfilename, "w")\n'
BLOCK1 = f"""\
        {TAG}: inicio 1
        try:
            with open("/run/tfmenu_progress_" + self.ip) as _tf_f:
                _tf_area, _tf_nonce = [int(_x, 16) for _x in _tf_f.read().split()[:2]]
            if _tf_area < len(data):
                _tf_area = None
        except Exception:
            _tf_area = None
        {TAG}: fin 1
"""
ANCHOR2 = """                progressfile.write(str(percentage) + '\\n')
                progressfile.flush()
"""
BLOCK2 = f"""\
                {TAG}: inicio 2
                if _tf_area is not None:
                    try:
                        self.__upload(sequence, _tf_area, b"TFPR" + struct.pack(">II", _tf_nonce, percentage) + bytes(4), False)
                        sequence += 1
                    except Exception:
                        _tf_area = None
                {TAG}: fin 2
"""


def strip(s):
    out, skip = [], False
    for line in s.splitlines(keepends=True):
        if TAG in line and ": inicio" in line:
            skip = True
            continue
        if TAG in line and ": fin" in line:
            skip = False
            continue
        if not skip:
            out.append(line)
    return "".join(out)


def main():
    path = sys.argv[1]
    undo = "--undo" in sys.argv
    with open(path, newline="") as f:
        s = f.read()
    present = TAG in s
    if undo:
        if not present:
            print("no estaba parcheado")
            return 0
        s = strip(s)
    else:
        if present:
            print("ya estaba parcheado")
            return 0
        if s.count(ANCHOR1) != 1 or s.count(ANCHOR2) != 1 or "import struct" not in s:
            print("no encuentro donde parchear; no toco nada")
            return 1
        s = s.replace(ANCHOR1, ANCHOR1 + BLOCK1).replace(ANCHOR2, ANCHOR2 + BLOCK2)
    with open(path + ".tmp", "w", newline="") as f:
        f.write(s)
    os.replace(path + ".tmp", path)
    print("deshecho" if undo else "parcheado")
    return 0


if __name__ == "__main__":
    sys.exit(main())
