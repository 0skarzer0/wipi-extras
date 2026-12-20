#!/bin/bash
# Instala los añadidos de wipi-extras en una Raspberry con WiPi Netbooter.
#
#   sudo ./install.sh osm        menú en pantalla con la foto del juego
#   sudo ./install.sh vmu        Visual Memory de los juegos dc2naomi en ficheros .vmu
#   sudo ./install.sh vcard      tarjetas de Initial D (lector virtual) en ficheros .card
#   sudo ./install.sh all        las tres cosas
#   sudo ./install.sh undo-osm   vuelve al menú y al netdimm_menu.py originales
#   sudo ./install.sh undo-vmu   vuelve al wipiloader.py original (los scripts se quedan, sin usarse)
#   sudo ./install.sh undo-vcard vuelve al wipiloader.py y al netdimm_menu.py de antes de vcard
#   sudo ./install.sh triforce  menú en pantalla para las DIMM marcadas "Sega Triforce" (hace falta
#                               osm-triforce/build/menu-base.bin, que no está en el repo: ver osm-triforce/README.md)
#   sudo ./install.sh undo-triforce  quita el paso al menú de Triforce
#   sudo ./install.sh dimm-alias  servicio que sigue a la NetDIMM de la Triforce cuando Mario Kart le cambia la IP
#                               (10.0.0.3 -> 192.168.29.150): ver osm-triforce/pi/dimm_alias.sh
#   sudo ./install.sh undo-dimm-alias  quita ese servicio
#
# Se puede repetir sin miedo (por ejemplo tras actualizar WiPi): guarda los originales solo la primera vez.
set -e
cd "$(dirname "$0")"

PIFORCE=/sbin/piforce
NB=$PIFORCE/dm_netboot
MENU=$NB/homebrew/netbootmenu

backup() {   # copia el original solo si no hay ya una copia
    [ -e "$1.orig_osm" ] || cp -p "$1" "$1.orig_osm"
}

install_osm() {
    echo "== Menú con foto"
    python3 -c "import PIL" 2>/dev/null || echo "AVISO: falta python3-pil (Pillow); el menú saldrá sin fotos"
    backup "$MENU/netbootmenu.bin"
    backup "$MENU/netbootmenu.bin.dark"
    cp osm-fotos/netbootmenu_fotos.bin "$MENU/netbootmenu.bin.fotos"
    # El tema oscuro de WiPi copia netbootmenu.bin.dark encima de netbootmenu.bin: que sea también el de las fotos.
    cp osm-fotos/netbootmenu_fotos.bin "$MENU/netbootmenu.bin.dark"
    cp osm-fotos/netbootmenu_fotos.bin "$MENU/netbootmenu.bin"
    python3 osm-fotos/patch_netdimm_menu.py "$NB/scripts/netdimm_menu.py"
    python3 fixes/patch_menulauncher.py || true  # evita varias instancias del menu (Communication Error)
    python3 -m py_compile "$NB/scripts/netdimm_menu.py"
    md5sum "$MENU/netbootmenu.bin"
}

undo_osm() {
    echo "== Menú original"
    for f in "$MENU/netbootmenu.bin" "$MENU/netbootmenu.bin.dark" "$NB/scripts/netdimm_menu.py"; do
        [ -e "$f.orig_osm" ] && cp -p "$f.orig_osm" "$f" && echo "restaurado $f"
    done
}

install_vmu() {
    echo "== VMU en ficheros"
    cp vmu/dc2naomi_send.py vmu/dc2naomi_vmu.py "$PIFORCE/"
    python3 vmu/patch_wipiloader.py "$PIFORCE/wipiloader.py"
    python3 -m py_compile "$PIFORCE/wipiloader.py"
}

install_vcard() {
    echo "== Tarjetas de Initial D en ficheros"
    cp initiald-cards/vcard_pi.py "$PIFORCE/"
    python3 initiald-cards/patch_wipiloader.py "$PIFORCE/wipiloader.py"
    python3 -m py_compile "$PIFORCE/wipiloader.py"
    python3 initiald-cards/patch_netdimm_menu.py "$NB/scripts/netdimm_menu.py"
    python3 -m py_compile "$NB/scripts/netdimm_menu.py"
}

undo_vcard() {
    echo "== wipiloader.py de antes de vcard"
    [ -e "$PIFORCE/wipiloader.py.orig_vcard" ] && cp -p "$PIFORCE/wipiloader.py.orig_vcard" "$PIFORCE/wipiloader.py" && echo "restaurado"
    [ -e "$NB/scripts/netdimm_menu.py.orig_vcard" ] && cp -p "$NB/scripts/netdimm_menu.py.orig_vcard" "$NB/scripts/netdimm_menu.py" && echo "restaurado el menú"
}

install_triforce() {
    echo "== Menú en pantalla para Triforce"
    if [ ! -f osm-triforce/build/menu-base.bin ]; then
        echo "falta osm-triforce/build/menu-base.bin (se hace en el PC con tools/empaquetar.py)"; exit 1
    fi
    mkdir -p "$NB/homebrew/triforcemenu"
    cp osm-triforce/build/menu-base.bin "$NB/homebrew/triforcemenu/menu-base.bin"
    cp osm-triforce/pi/triforce_menu.py osm-triforce/tools/menu_data.py osm-triforce/tools/assets.py "$NB/scripts/"
    python3 osm-triforce/pi/patch_netdimm_menu.py "$NB/scripts/netdimm_menu.py"
    # Barra de carga: netdimm.py escribe el % en la DIMM mientras manda el juego (solo si el menú lo pide)
    python3 osm-triforce/pi/patch_netdimm_progress.py "$NB/netdimm/netdimm.py"
    # Web: "On-Screen Menu" como juego por defecto también para las DIMM de Triforce
    python3 osm-triforce/pi/patch_dimms_php.py /var/www/html/dimms.php
    python3 -m py_compile "$NB/netdimm/netdimm.py"
    python3 -m py_compile "$NB/scripts/netdimm_menu.py" "$NB/scripts/triforce_menu.py" "$NB/scripts/menu_data.py"
    # Juegos de Triforce activos en romsinfo.csv, más el MAME y el F-Zero GX, con sus fotos.
    python3 osm-triforce/pi/csv_triforce.py --apply
}

undo_triforce() {
    echo "== Sin menú de Triforce"
    python3 osm-triforce/pi/patch_netdimm_menu.py "$NB/scripts/netdimm_menu.py" --undo
    python3 osm-triforce/pi/patch_netdimm_progress.py "$NB/netdimm/netdimm.py" --undo
    python3 osm-triforce/pi/patch_dimms_php.py /var/www/html/dimms.php --undo
}

install_dimm_alias() {
    echo "== Servicio dimm-alias"
    cp osm-triforce/pi/dimm_alias.sh "$PIFORCE/dimm_alias.sh"
    chmod +x "$PIFORCE/dimm_alias.sh"
    cat > /etc/systemd/system/dimm-alias.service <<EOF2
[Unit]
Description=Sigue a la NetDIMM de la Triforce cuando un juego le cambia la IP (wipi-extras)
After=network.target

[Service]
ExecStart=/bin/sh $PIFORCE/dimm_alias.sh 10.0.0.3 192.168.29.150 192.168.29.1/24 eth0
Restart=always

[Install]
WantedBy=multi-user.target
EOF2
    systemctl daemon-reload
    systemctl enable dimm-alias.service
    systemctl restart dimm-alias.service
}

undo_dimm_alias() {
    echo "== Sin servicio dimm-alias"
    systemctl disable --now dimm-alias.service 2>/dev/null || true
    rm -f /etc/systemd/system/dimm-alias.service
    systemctl daemon-reload
    ip addr del 192.168.29.1/24 dev eth0 2>/dev/null || true
}

undo_vmu() {
    echo "== wipiloader.py original"
    [ -e "$PIFORCE/wipiloader.py.orig" ] && cp -p "$PIFORCE/wipiloader.py.orig" "$PIFORCE/wipiloader.py" && echo "restaurado"
}

case "$1" in
    osm) install_osm ;;
    vmu) install_vmu ;;
    vcard) install_vcard ;;
    all) install_osm; install_vmu; install_vcard ;;   # vcard después de osm: los dos tocan el menú
    undo-osm) undo_osm ;;
    undo-vmu) undo_vmu ;;
    undo-vcard) undo_vcard ;;
    triforce) install_triforce ;;
    undo-triforce) undo_triforce ;;
    dimm-alias) install_dimm_alias ;;
    undo-dimm-alias) undo_dimm_alias ;;
    *) sed -n 2,20p "$0"; exit 1 ;;
esac
echo "Hecho."
