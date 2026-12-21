#!/usr/bin/env python3
"""Menu en pantalla de WiPi para la Triforce (wipi-extras/osm-triforce).

netdimm_menu.py (parcheado por patch_netdimm_menu.py) pasa aqui, con los mismos argumentos, cuando la DIMM esta
marcada como "Sega Triforce" en dimms.csv. Hace lo mismo que netdimm_menu.py para NAOMI, con estas diferencias:

- La lista son las filas de romsinfo.csv del sistema "Sega Triforce" (activas y con el fichero en la carpeta).
- La imagen del menu es la de Triforce (menu-base.bin); lista, ajustes y fotos van al final, en big-endian
  (menu_data.py). Los datos que manda el menu (indice elegido, ajustes) tambien vienen en big-endian.
- Al elegir un juego no lo manda este script: llama a wipiloader.py como la web, para que haya emulador de tarjetas,
  OpenJVS, OpenFFB, VMU, etc. igual que al cargarlo desde la web.
- Sin ajustes por juego (EEPROM y parches de NAOMI).
- No hay conversacion por el buzon de la NetDIMM: en la Triforce la NetDIMM no recoge las respuestas del menu
  (probado 2026-12-20). El menu se contesta a si mismo y deja la eleccion y sus ajustes en la DIMM, 4 KB por debajo
  del buzon; este script los lee con receive_chunk (ver wait_selection y tf_host_post en src/tf_main.c).

Uso (lo lanza netdimm_menu.py): triforce_menu.py IP ROMDIR [--persistent] [--verbose] [...]
"""
import argparse
import csv
import os
import random
import struct
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.realpath(__file__))
sys.path.insert(0, HERE)
# netdimm está en dm_netboot/, no instalado: netdimm_menu lo ve porque su lanzador añade esa carpeta,
# pero tras el os.execv de patch_netdimm_menu.py hay que añadirla aquí.
sys.path.insert(1, os.path.dirname(HERE))

import yaml  # noqa: E402
from netdimm import NetDimm, NetDimmException  # noqa: E402
try:
    from netdimm import CRCStatusEnum  # noqa: E402
except ImportError:
    from netdimm.netdimm import CRCStatusEnum  # noqa: E402
import menu_data  # noqa: E402

ROOT = os.path.realpath(os.path.join(HERE, ".."))
BASE_IMAGE = os.path.join(ROOT, "homebrew", "triforcemenu", "menu-base.bin")
SETTINGS_FILE = os.path.join(ROOT, ".triforce_menu_settings.yaml")
ROMSINFO = "/var/www/html/csv/romsinfo.csv"
IMAGES_DIR = "/var/www/html/images"
THUMBS_CACHE = "/boot/config/osmthumbs-tf"
WIPILOADER = "/sbin/piforce/wipiloader.py"
SYSTEM = "Sega Triforce"
# El SegaBoot de la placa se queda en "Loading a game program 0%" con la imagen de 2 MB; rellena con ceros
# hasta 32 MB arranca (probado 2026-12-20). Los datos del menu van por posicion, el relleno al final no les afecta.
MIN_IMAGE = 32 << 20

# Avisos del menu en la DIMM (src/tf_main.c, tf_host_post): dos registros de 0x80 bytes, big-endian, 4 KB por
# debajo del buzon (tamano de la DIMM - 0x700000). +0x00 ajustes, +0x80 eleccion.
HOST_REC_MAGIC = b"TFM1"
HOST_GO_MAGIC = b"TFGO"      # lo escribe la Pi en +0x100 al terminar de mandar el juego
HOST_GO_OFFSET = 0x100
HOST_PROGRESS_OFFSET = 0x110  # "TFPR" + numero + %: lo escribe netdimm.py parcheado (patch_netdimm_progress.py)
MAILBOX_FROM_TOP = 0x700000
HOST_AREA_BELOW_MAILBOX = 0x1000
BOOT_WAIT = 25          # segundos tras el reinicio antes de leer la DIMM (SegaBoot cargando el menu)
POLL = 0.5
# Al encender (2026-12-21, en la placa): la NetDIMM conserva la imagen y la Triforce arranca sola lo que tenga, tras
# "Initializing media board" (el error 31 solo sale con la DIMM vacia). Si ya es el menu, no se manda nada: se lee
# de la DIMM su numero de envio y su lista de juegos y se espera su eleccion (ADOPT_WAIT s tras encender, para no
# estorbar el arranque). Si es otra cosa, se manda el menu a los SETTLE_WAIT s. Mandar mientras la Triforce arranca
# la deja en negro, y un menu ya en marcha (o caido) no se reinicia con la orden de la NetDIMM: por eso no se
# reenvia nunca por falta de senales de vida (MAX_RESENDS = 0); el aviso (tipo 3) solo se apunta en el registro.
#
# Y la causa de fondo (2026-12-21): la memoria de la NetDIMM es RAM normal y al apagar conserva casi todo, con bits
# cambiados. Los juegos van con CRC y al encender no pasan la comprobacion: error 31. El menu iba sin CRC (como en
# NAOMI) y la Triforce arrancaba la imagen estropeada (caidas en FreeType). Ahora va con CRC, y al encender se espera a
# que la NetDIMM acabe de comprobarlo (CRC_WAIT como mucho): INVALID = error 31 en pantalla, se manda el menu a los
# ERR31_MARGIN s; VALID = la imagen esta bien y la Triforce la arranca (si es el menu se adopta; si es un juego, se
# manda el menu a los SETTLE_WAIT s). DISABLED (menu viejo, sin CRC): no se puede saber; como un juego.
ADOPT_WAIT = 30
SETTLE_WAIT = 120
CRC_WAIT = 180
HELLO_WAIT = 60
ERR31_MARGIN = 5
ALIVE_TIMEOUT = 60
MAX_RESENDS = 0
RETRY = "reintentar"

DEFAULTS = dict(last_game_file=None, enable_analog=False, use_filenames=False, disable_sound=False,
                joy1_calibration=[0x80, 0x80, 0x50, 0xB0, 0x50, 0xB0],
                joy2_calibration=[0x80, 0x80, 0x50, 0xB0, 0x50, 0xB0])


def read_text(path, default=""):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return default


def settings_load(ip):
    s = dict(DEFAULTS)
    try:
        with open(SETTINGS_FILE) as f:
            data = yaml.safe_load(f) or {}
        mine = data.get(ip) or {}
        for k in s:
            if k in mine:
                s[k] = mine[k]
    except (OSError, yaml.YAMLError, AttributeError):
        pass
    return s


def settings_save(ip, s):
    try:
        with open(SETTINGS_FILE) as f:
            data = yaml.safe_load(f) or {}
    except (OSError, yaml.YAMLError):
        data = {}
    data[ip] = s
    with open(SETTINGS_FILE + ".tmp", "w") as f:
        yaml.dump(data, f)
    os.replace(SETTINGS_FILE + ".tmp", SETTINGS_FILE)


def game_list(romdir):
    """[(fichero, nombre, serie, imagen, openjvs, openffb)] de Triforce, en orden alfabetico."""
    present = {f for f in os.listdir(romdir) if os.path.isfile(os.path.join(romdir, f))}
    games = []
    with open(ROMSINFO, newline="") as f:
        for row in csv.reader(f):
            if len(row) < 17 or row[0] != SYSTEM or row[12] != "Yes" or row[1] not in present:
                continue
            games.append((row[1], row[4].replace("(", "").replace(")", ""), "{:<4}".format(row[16]).encode()[:4],
                          row[2], row[14], row[15]))
    return sorted(games, key=lambda g: g[1])


def thumb_cached(image):
    """Foto de un juego como menu_data.thumb(), guardada en THUMBS_CACHE para no convertirla cada vez."""
    path = os.path.join(IMAGES_DIR, image) if image else ""
    if not image or not os.path.isfile(path):
        return None
    st = os.stat(path)
    name = os.path.join(THUMBS_CACHE, "{}.{}.{}.tf1".format(image.replace("/", "_"), int(st.st_mtime), st.st_size))
    try:
        with open(name, "rb") as f:
            data = f.read()
        w, h = struct.unpack(">HH", data[:4])
        return w, h, data[4:]
    except (OSError, struct.error):
        pass
    t = menu_data.thumb(path)
    if t is None:
        return None
    try:
        os.makedirs(THUMBS_CACHE, exist_ok=True)
        for old in os.listdir(THUMBS_CACHE):
            if old.startswith(image.replace("/", "_") + ".") and old.endswith(".tf1"):
                os.remove(os.path.join(THUMBS_CACHE, old))
        with open(name + ".tmp", "wb") as f:
            f.write(struct.pack(">HH", t[0], t[1]) + t[2])
        os.replace(name + ".tmp", name)
    except OSError as e:
        print(f"Fotos: no se pudo guardar {image}: {e}")
    return t


def build_menu(games, s, args, force_players, nonce=0):
    last = 0
    for i, g in enumerate(games):
        if g[0] == s["last_game_file"]:
            last = i
    settings = dict(enable_analog=1 if s["enable_analog"] else 0, debug=1 if args.debug_mode else 0,
                    boot_selection=last, region=0, use_filenames=1 if s["use_filenames"] else 0,
                    disable_sound=1 if s["disable_sound"] else 0, joy1=s["joy1_calibration"],
                    joy2=s["joy2_calibration"], force_players=force_players, nonce=nonce)
    font = None
    if args.fallback_font:
        with open(args.fallback_font, "rb") as f:
            font = f.read()
    thumbs = []
    for g in games:
        try:
            thumbs.append(thumb_cached(g[3]))
        except Exception as e:   # una foto rota no deja sin menu
            print(f"Fotos: {g[3]}: {e}")
            thumbs.append(None)
    print(f"Fotos: {sum(t is not None for t in thumbs)} de {len(games)} juegos")
    with open(args.exe, "rb") as f:
        base = f.read()
    return menu_data.build(base, [(g[1], g[2], g[3]) for g in games], settings, thumbs, font)


def launch_game(ip, game, nonce=0):
    """Como la web (load.php): wipiloader.py ROM DIMM RELAYMODE ZEROMODE OPENJVS OPENFFB. Al terminar de mandar el
    juego (WiPi escribe COMPLETE en /var/log/progress_IP), deja "TFGO" en la DIMM para que el menu se reinicie: en la
    placa la NetDIMM no le pasa la orden de reinicio."""
    cmd = [sys.executable, WIPILOADER, game[0], ip, read_text("/sbin/piforce/relaymode.txt", "relayoff"),
           read_text("/sbin/piforce/zeromode.txt", "hackoff"), game[4] or "generic", game[5] or "generic"]
    print("Lanzando", " ".join(cmd))
    progress = f"/var/log/progress_{ip}"
    # Para la barra de carga del menu: netdimm.py (parcheado) escribe el % en la DIMM si encuentra este fichero.
    hint = f"/run/tfmenu_progress_{ip}"
    try:
        area = host_area(NetDimm(ip))
        with open(hint, "w") as f:
            f.write(f"{area + HOST_PROGRESS_OFFSET:x} {nonce:x}\n")
    except OSError:
        pass
    start = time.time()
    try:
        _send_and_wait(cmd, ip, nonce, progress, start)
    finally:
        try:
            os.remove(hint)
        except OSError:
            pass


def _send_and_wait(cmd, ip, nonce, progress, start):
    proc = subprocess.Popen(cmd)
    while time.time() - start < 20 * 60:
        try:
            if os.path.getmtime(progress) >= start and read_text(progress).endswith("COMPLETE"):
                break
        except OSError:
            pass
        if proc.poll() is not None and time.time() - start > 5:
            try:
                if os.path.getmtime(progress) >= start:
                    break
            except OSError:
                pass
            print("wipiloader ha terminado sin mandar el juego")
            return
        time.sleep(1.0)
    else:
        print("El envio no ha terminado en 20 minutos")
        return
    time.sleep(1.0)
    send_go(ip, nonce)


def send_go(ip, nonce):
    """TFGO + numero en la zona de avisos: el menu con ese numero, si esta esperando, se reinicia."""
    try:
        netdimm = NetDimm(ip)
        area = host_area(netdimm)
        netdimm.send_chunk(area + HOST_GO_OFFSET, HOST_GO_MAGIC + struct.pack(">I", nonce) + b"\0" * 24)
        print("Aviso al menu para que se reinicie (TFGO)")
    except NetDimmException as e:
        print(f"No se pudo avisar al menu: {e}")


def host_area(netdimm):
    size = 0
    try:
        size = (netdimm.info().memory_size or 0) << 20
    except (NetDimmException, AttributeError, TypeError):
        pass
    if size < (64 << 20):
        size = 512 << 20
    return size - MAILBOX_FROM_TOP - HOST_AREA_BELOW_MAILBOX


def parse_record(rec, nonce):
    if len(rec) < 0x54 or rec[0:4] != HOST_REC_MAGIC:
        return None
    rnonce, seq, kind, index = struct.unpack(">IIII", rec[4:20])
    if rnonce != nonce:
        return None
    return seq, kind, index, rec[20:84]


def save_config_record(ip, s, cfg):
    v = struct.unpack(">IIIIIIIIBBBBBBBBBBBB", cfg[:44])
    rest = v[8:]
    s["enable_analog"] = v[2] != 0
    s["use_filenames"] = v[6] != 0
    s["disable_sound"] = v[7] != 0
    s["joy1_calibration"] = [rest[0], rest[1], rest[4], rest[5], rest[6], rest[7]]
    s["joy2_calibration"] = [rest[2], rest[3], rest[8], rest[9], rest[10], rest[11]]
    settings_save(ip, s)
    print("Ajustes guardados")


def menu_in_dimm(ip, base_len):
    """Si la DIMM tiene un menu de Triforce (de cualquier compilacion): (numero de envio, [(nombre, serie)], cabecera).
    Si no, None."""
    try:
        netdimm = NetDimm(ip)
        data = netdimm.receive_chunk(0, base_len + 0x10000)
        pos = data.find(menu_data.MAGIC)
        if pos < 0:
            return None
        cfg_off, cfg_len = struct.unpack(">II", data[pos + 8:pos + 16])
        if not (pos < cfg_off < MIN_IMAGE and 64 <= cfg_len):
            return None
        cfg = netdimm.receive_chunk(cfg_off, 64)
        size, count = struct.unpack(">II", cfg[0:8])
        nonce = struct.unpack(">I", cfg[60:64])[0]
        if size != 64 or count > 1000 or 64 + 136 * count > cfg_len:
            return None
        gl = netdimm.receive_chunk(cfg_off + 64, 136 * count) if count else b""
        names = [(gl[i:i + 128].split(b"\0")[0].decode("utf-8", "replace"), gl[i + 128:i + 132])
                 for i in range(0, 136 * count, 136)]
        return nonce, names, data[:32]
    except (NetDimmException, struct.error, OSError) as e:
        print(f"No he podido leer la DIMM: {e}")
        return None


def crc_status_after_boot(ip):
    """Estado del CRC de la imagen de la DIMM cuando la NetDIMM termina de comprobarlo al encender."""
    t0 = time.time()
    last = None
    while time.time() - t0 < CRC_WAIT:
        try:
            st = NetDimm(ip).info().game_crc_status
            if st != last:
                print(f"CRC de la DIMM: {st.name}")
                last = st
            if st != CRCStatusEnum.STATUS_CHECKING:
                return st
        except (NetDimmException, AttributeError, OSError) as e:
            print(f"No he podido leer el estado de la DIMM: {e}")
        time.sleep(2.0)
    return last


def read_heartbeat(ip):
    """Latido del menu (+0x180): (numero, contador, estado) o None."""
    try:
        netdimm = NetDimm(ip)
        rec = netdimm.receive_chunk(host_area(netdimm) + 0x180, 0x20)
    except NetDimmException:
        return None
    if rec[0:4] != b"TFHB":
        return None
    return struct.unpack(">III", rec[4:16])


def wait_heartbeat(ip, nonce):
    """Espera a que el menu con este numero de senales de vida (el contador del latido cambia; lo que quedo del
    arranque anterior no cambia). Devuelve su estado (0 imagen bien, 1 estropeada, 2 sin suma) o None si no llega
    en HELLO_WAIT s."""
    t0 = time.time()
    first = read_heartbeat(ip)
    while time.time() - t0 < HELLO_WAIT:
        time.sleep(1.0)
        hb = read_heartbeat(ip)
        if hb and hb[0] == nonce and (first is None or hb[1] != first[1]):
            state = min(hb[2], 2)
            print(f"Latido del menu: {('imagen bien', 'imagen estropeada', 'sin suma')[state]}")
            return state
    return None


def clear_records(ip):
    """Borra eleccion, TFGO y % (+0x80..+0x120) de una vez anterior con el mismo numero (menu que ya estaba)."""
    netdimm = NetDimm(ip)
    netdimm.send_chunk(host_area(netdimm) + 0x80, bytes(0xA0))


def wait_selection(ip, games, s, nonce, head, watch=False):
    """Espera a que el menu deje la eleccion en la DIMM; devuelve el juego, o None si la DIMM ya tiene otra cosa
    (p. ej. se ha mandado un juego desde la web). Con watch, devuelve RETRY si el menu no da senales de vida."""
    netdimm = NetDimm(ip)
    t0 = time.time()
    alive = False
    time.sleep(BOOT_WAIT)
    area = host_area(netdimm)
    print(f"Esperando la eleccion en la DIMM (0x{area:08X})")
    last_cfg = None
    last_bad = None
    n = 0
    while True:
        try:
            data = netdimm.receive_chunk(area, 0x100)
            cfg = parse_record(data[0:0x80], nonce)
            if not alive and (cfg or parse_record(data[0x80:0x100], nonce)):
                alive = True
                print("El menu esta en marcha")
            if watch and not alive and time.time() - t0 > ALIVE_TIMEOUT:
                print(f"El menu no da senales de vida en {ALIVE_TIMEOUT} s")
                return RETRY
            if cfg and cfg[1] == 2 and cfg[0] != last_cfg:
                last_cfg = cfg[0]
                save_config_record(ip, s, cfg[3])
            sel = parse_record(data[0x80:0x100], nonce)
            if sel and sel[1] == 1:
                index = sel[2]
                if index < len(games) and games[index] is not None:
                    print(f"Elegido {games[index][1]}")
                    s["last_game_file"] = games[index][0]
                    settings_save(ip, s)
                    return games[index]
                if sel[0] != last_bad:
                    last_bad = sel[0]
                    print(f"Indice {index} fuera de la lista o juego que ya no esta ({len(games)})")
            n += 1
            if n % 20 == 0 and netdimm.receive_chunk(0, len(head)) != head:
                print("La DIMM ya no tiene el menu: fin")
                return None
        except NetDimmException as e:
            print(f"Fallo leyendo la DIMM: {e}")
            time.sleep(2.0)
        time.sleep(POLL)


def uptime():
    try:
        with open("/proc/uptime") as f:
            return float(f.read().split()[0])
    except (OSError, ValueError):
        return 1e9


def wait_power_cycle(ip):
    """Como netdimm_menu.py --persistent: esperar a que se apague el mueble y a que vuelva."""
    fails = 0
    while fails < 5:
        alive = subprocess.call(["ping", "-c1", "-W1", ip], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) == 0
        fails = 0 if alive else fails + 1
        time.sleep(2.0 if fails == 0 else 1.0)
    print("Esperando a que vuelva el mueble...")
    while True:
        try:
            if NetDimm(ip).info() is not None:
                return
        except NetDimmException:
            time.sleep(1.0)


def main():
    ap = argparse.ArgumentParser(description="Menu en pantalla para la Triforce")
    ap.add_argument("ip")
    ap.add_argument("romdir")
    ap.add_argument("--exe", default=BASE_IMAGE)
    ap.add_argument("--fallback-font", default=None)
    ap.add_argument("--force-analog", action="store_true")
    ap.add_argument("--force-players", type=int, default=0)
    ap.add_argument("--force-use-filenames", action="store_true")
    ap.add_argument("--persistent", action="store_true")
    ap.add_argument("--debug-mode", action="store_true")
    ap.add_argument("--verbose", action="store_true")
    args, _ = ap.parse_known_args()   # las opciones de NAOMI (region, patchdir...) no se usan
    if "netbootmenu" in os.path.basename(args.exe):   # netdimm_menu.py pasa el menu de NAOMI
        args.exe = BASE_IMAGE

    import logging
    logging.basicConfig(filename="/var/log/triforce_menu.log", format="%(asctime)s %(message)s", filemode="w")
    logger = logging.getLogger()
    logger.setLevel(logging.DEBUG)
    sys.stderr.write = logger.error
    sys.stdout.write = logger.info

    s = settings_load(args.ip)
    if args.force_analog:
        s["enable_analog"] = True
    if args.force_use_filenames:
        s["use_filenames"] = True
    force_players = args.force_players if 1 <= args.force_players <= 4 else 0

    # Solo un proceso por DIMM: menulauncher.py cierra los de netdimm_menu, no este (2026-12-21: al lanzar el menu
    # desde la web quedaban dos vigilando la DIMM).
    mine = set()   # este proceso y los que lo lanzaron (sudo, sh), que tambien llevan el nombre en la orden
    pid = os.getpid()
    while pid > 1 and pid not in mine:
        mine.add(pid)
        try:
            with open(f"/proc/{pid}/stat") as f:
                pid = int(f.read().rsplit(")", 1)[1].split()[1])
        except (OSError, ValueError, IndexError):
            break
    try:
        for pid in subprocess.run(["pgrep", "-f", "python3 [^ ]*triforce_menu.py " + args.ip], capture_output=True,
                                  text=True).stdout.split():
            if int(pid) not in mine:
                os.kill(int(pid), 9)
                print(f"Cierro el proceso anterior del menu ({pid})")
    except (OSError, ValueError):
        pass

    # Recien encendida la Triforce (la Pi arranca con ella, o vuelve tras apagar el mueble). Una sola vez por arranque
    # de la Pi: si luego se lanza el menu desde la web en esos 10 minutos, se manda ya (2026-12-21).
    flag = f"/run/tfmenu_settled_{args.ip}"
    settle = uptime() < 600 and not os.path.exists(flag)
    try:
        open(flag, "w").close()
    except OSError:
        pass
    resends = 0
    replace_nonce = None
    while True:
        games = game_list(os.path.abspath(args.romdir))
        if settle:
            settle = False
            status = crc_status_after_boot(args.ip)
            stale = None
            if status in (CRCStatusEnum.STATUS_INVALID, CRCStatusEnum.STATUS_BAD_MEMORY):
                print(f"La imagen de la DIMM no pasa el CRC (error 31): mando el menu a los {ERR31_MARGIN} s")
                time.sleep(ERR31_MARGIN)
            else:
                with open(args.exe, "rb") as f:
                    base_len = len(f.read())
                time.sleep(ADOPT_WAIT)
                stale = menu_in_dimm(args.ip, base_len)
            if stale:
                nonce, names, head = stale
                state = wait_heartbeat(args.ip, nonce)
                if state in (0, 2):
                    print(f"La DIMM ya tiene el menu ({len(names)} juegos, numero {nonce:08x}) y "
                          f"{'esta bien' if state == 0 else 'no lleva suma (de antes)'}: no lo mando")
                    byname = {(g[1].encode("utf-8")[:127].decode("utf-8", "replace"), g[2]): g for g in games}
                    mapped = [byname.get(n) for n in names]
                    game = None
                    try:
                        clear_records(args.ip)
                        game = wait_selection(args.ip, mapped, s, nonce, head)
                    except NetDimmException as e:
                        print(f"Fallo con la NetDIMM: {e}")
                    if game is not None:
                        launch_game(args.ip, game, nonce)
                        if not args.persistent:
                            return 0
                        print("Esperando a que se apague el mueble para volver a mandar el menu...")
                        wait_power_cycle(args.ip)
                        settle = True
                    elif not args.persistent:
                        return 0
                    continue
                why = "esta estropeado" if state == 1 else f"no da senales de vida en {HELLO_WAIT} s"
                print(f"El menu de la DIMM {why}: mando otro y le pido que se reinicie (TFGO)")
                replace_nonce = nonce
            elif status not in (CRCStatusEnum.STATUS_INVALID, CRCStatusEnum.STATUS_BAD_MEMORY):
                print(f"La DIMM no tiene el menu ({status}): lo mando dentro de {SETTLE_WAIT} s")
                time.sleep(SETTLE_WAIT)
        print(f"{len(games)} juegos de Triforce")
        nonce = random.randint(1, 0xFFFFFFFF)
        image = build_menu(games, s, args, force_players, nonce)
        image = image.ljust(MIN_IMAGE, b"\0")
        game = None
        try:
            print("Mandando el menu a la NetDIMM...")
            netdimm = NetDimm(args.ip, log=print if args.verbose else None)
            # Sin CRC de la NetDIMM: con CRC, mientras el menu corre la NetDIMM no acepta otro juego (2026-12-21);
            # la imagen estropeada al apagar la detecta el propio menu con su suma (menu_data.build).
            netdimm.send(image, disable_crc_check=True)
            # La orden de reinicio cierra la carga en la NetDIMM: sin ella, el SegaBoot se queda en "Loading a game
            # program 0%" (2026-12-21). Al menu en marcha no le llega, por eso ademas TFGO con su numero.
            netdimm.reboot()
            if replace_nonce is not None:
                time.sleep(1.0)
                send_go(args.ip, replace_nonce)
                replace_nonce = None
            game = wait_selection(args.ip, games, s, nonce, image[:32], watch=resends < MAX_RESENDS)
        except NetDimmException as e:
            print(f"Fallo con la NetDIMM: {e}")
        if game == RETRY:
            resends += 1
            print(f"Vuelvo a mandar el menu ({resends}/{MAX_RESENDS})")
            continue
        resends = 0
        if game is not None:
            launch_game(args.ip, game, nonce)
        if not args.persistent:
            return 0
        if game is not None:
            print("Esperando a que se apague el mueble para volver a mandar el menu...")
            wait_power_cycle(args.ip)
            settle = True
        else:
            time.sleep(5)


if __name__ == "__main__":
    sys.exit(main())
