#!/usr/bin/env python3
"""Makes WiPi send the *_vcard* images with vcard_pi.py (each game's card reader card in a .card file).

Usage: python3 patch_wipiloader.py /sbin/piforce/wipiloader.py

Works on the original wipiloader.py and on one already patched for the dc2naomi VMU (vmu/). Keeps a copy of the
file as wipiloader.py.orig_vcard (only the first time). Running it again on a patched file does nothing. Games that
are not *_vcard* are sent exactly as before; before any game is sent, the card watcher of the previous one (if any)
takes a last look at the board and stops.
"""
import os
import shutil
import sys

VCARD = """    # Initial D and other card reader games: the card lives in JUEGO_vcard.card next to the image
    # (https://github.com/0skarzer0/wipi-extras, initiald-cards/). The previous file is wipiloader.py.orig_vcard
    if exists('/sbin/piforce/vcard_pi.py'):
        os.system('sudo python3 /sbin/piforce/vcard_pi.py stop '+activedimm)
"""
SEND = """    if '_vcard' in romfile and exists('/sbin/piforce/vcard_pi.py'):
        loaderCommand = 'sudo python3 /sbin/piforce/vcard_pi.py send '+activedimm+' '+romfile
"""

# wipiloader.py patched for the dc2naomi VMU
VMU_IF = "    if '_dc2naomi' in romfile and exists('/sbin/piforce/dc2naomi_send.py'):\n"
# original wipiloader.py
ORIG = """    loaderCommand = 'sudo python3 /sbin/piforce/dm_netboot/netdimm_send '+activedimm+' '+romfile+' --disable-crc'
    os.system(loaderCommand)
"""


def patch(text):
    if "vcard_pi.py" in text:
        return None
    if text.count(VMU_IF) == 1:
        return text.replace(VMU_IF, VCARD + SEND + VMU_IF.replace("    if ", "    elif ", 1))
    if text.count(ORIG) == 1:
        body = "    else:\n" + "".join("    " + l + "\n" for l in ORIG.splitlines()[:1]) + ORIG.splitlines(True)[1]
        text = text.replace(ORIG, VCARD + SEND + body)
        if "def exists(" not in text and "import exists" not in text:
            text = "from os.path import exists\n" + text if not text.startswith("#!") else \
                text.replace("\n", "\nfrom os.path import exists\n", 1)
        return text
    raise ValueError("The netdimm_send lines were not found exactly once: WiPi's wipiloader.py changed?")


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 1
    path = sys.argv[1]
    with open(path, encoding="utf-8") as fp:
        text = fp.read()
    try:
        new = patch(text)
    except ValueError as e:
        print(e)
        return 1
    if new is None:
        print("Already patched")
        return 0
    backup = path + ".orig_vcard"
    if not os.path.exists(backup):
        shutil.copy2(path, backup)
    with open(path + ".tmp", "w", encoding="utf-8") as fp:
        fp.write(new)
    os.replace(path + ".tmp", path)
    print(f"Patched {path} (previous file in {backup})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
