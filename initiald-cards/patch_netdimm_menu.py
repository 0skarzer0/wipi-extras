#!/usr/bin/env python3
"""Makes WiPi's on-screen menu (netdimm_menu) send the *_vcard* images with their card (vcard_pi.py).

Usage: python3 patch_netdimm_menu.py /sbin/piforce/dm_netboot/scripts/netdimm_menu.py

The menu unpacks the chosen game into memory and sends it itself, without wipiloader.py. This puts the game's .card
into that memory (no extra copy: the Raspberry has little RAM) and starts the card watcher after the game is sent.
Works on the original menu and on the one patched by osm-fotos (run this one after it). Keeps a copy of the file as
netdimm_menu.py.orig_vcard (only the first time). Running it again on a patched file does nothing.
"""
import os
import shutil
import sys

INIT = "\n        selected_file = None\n"
INIT_NEW = INIT + "        vcard = None  # wipi-extras initiald-cards: (card file, address) of the game being sent\n"

UNZIP = "                                gamedata = FileBytes(fp)\n"
UNZIP_NEW = """                                # wipi-extras initiald-cards: the game's card goes into the image (vcard_pi.py)
                                if '_vcard' in filename and os.path.exists('/sbin/piforce/vcard_pi.py'):
                                    try:
                                        if '/sbin/piforce' not in sys.path:
                                            sys.path.append('/sbin/piforce')
                                        import vcard_pi
                                        vcard = vcard_pi.menu_prepare(args.ip, filename, fp)
                                    except Exception as e:
                                        print(f"vcard: {e}", file=sys.stderr)
                                        vcard = None
""" + UNZIP

SEND = "                netdimm.reboot()\n\n                # And clean up.\n"
SEND_NEW = """                netdimm.reboot()
                if vcard:
                    import vcard_pi
                    vcard_pi.start_watch(args.ip, vcard)
                    vcard = None

                # And clean up.
"""


def patch(text):
    if "vcard_pi" in text:
        return None
    for old in (INIT, UNZIP, SEND):
        if text.count(old) != 1:
            raise ValueError("Not found exactly once (WiPi's netdimm_menu.py changed?):\n" + old)
    return text.replace(INIT, INIT_NEW).replace(UNZIP, UNZIP_NEW).replace(SEND, SEND_NEW)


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
