#!/bin/bash
# Desde Git Bash en Windows: recursos, compilacion en el chroot de devkitPro de WSL (~/dkp-root, el mismo del MAME de
# Triforce) y copia de build/menu.dol. Despues, tools/empaquetar.py hace la imagen de la DIMM.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
B=$HERE/build
mkdir -p "$B/assets"
python -I "$HERE/tools/assets.py" "$(cygpath -w "$HERE/../osm-fotos/netbootmenu")" "$(cygpath -w "$B/assets")" > /dev/null
W=/mnt$(cd "$HERE/.." && pwd)   # /mnt/c/... visto desde WSL
cat > "$B/wsl.sh" <<EOF
set -e
W=$W
D=\$HOME/dkp-root/root/src/osmtf
rm -rf \$D; mkdir -p \$D/menu
cp -r \$W/osm-triforce/src \$W/osm-triforce/build.sh \$D/
cp -r \$W/osm-triforce/build/assets \$D/
cp \$W/osm-fotos/netbootmenu/*.c \$W/osm-fotos/netbootmenu/*.h \$D/menu/
chroot \$HOME/dkp-root /bin/bash -c 'bash /root/src/osmtf/build.sh'
cp \$D/out/menu.dol \$D/out/menu.elf \$W/osm-triforce/build/
EOF
MSYS_NO_PATHCONV=1 wsl -u root -- bash "$W/osm-triforce/build/wsl.sh"
