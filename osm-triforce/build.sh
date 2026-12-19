#!/bin/bash
# Se ejecuta DENTRO del chroot de devkitPro (lo lanza hacer.sh): compila el menu de NAOMI (menu/, copia de
# osm-fotos/netbootmenu) con la capa de Triforce (src/) y deja out/menu.dol.
set -e
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC
P=$DEVKITPPC/bin/powerpc-eabi-
S=/root/src/osmtf
O=$S/out
mkdir -p $O
CF="-O2 -mogc -mcpu=750 -meabi -mhard-float -DGEKKO -DFEATURE_FREETYPE -DFEATURE_ZLIB -Wall -Wno-unused
    -Wno-main -Wno-misleading-indentation -fno-asynchronous-unwind-tables -fno-unwind-tables
    -I$S/src/libnaomi -I$S/src/compat -I$S/src -I$S/menu
    -I$DEVKITPRO/libogc/include -I$DEVKITPRO/portlibs/ppc/include -I$DEVKITPRO/portlibs/ppc/include/freetype2"
OBJS=""
cc() { ${P}gcc $CF "$@"; }
for f in src/tf_main.c src/tf_gx.c src/tf_audio.c src/libnaomi/font.c src/libnaomi/utf8.c \
         src/libnaomi/message.c src/libnaomi/packet.c menu/screens.c menu/controls.c menu/thumbs.c assets/sprites.c; do
    o=$O/$(basename $f .c).o
    cc -c $S/$f -o $o
    OBJS="$OBJS $o"
done
cc -Dmain=menu_main -c $S/menu/main.c -o $O/menu_main.o
cc -include $S/src/tf_config.h -c $S/menu/config.c -o $O/config.o
${P}gcc -mogc -mcpu=750 -meabi -mhard-float -Wa,-I$S/assets -c $S/assets/assets.S -o $O/assets.o
OBJS="$OBJS $O/menu_main.o $O/config.o $O/assets.o"
${P}gcc -mogc -mcpu=750 -meabi -mhard-float -Wl,-Map,$O/menu.map -Wl,-e,tf_entry $OBJS \
    -L$DEVKITPRO/libogc/lib/cube -L$DEVKITPRO/portlibs/ppc/lib \
    -lfreetype -lpng16 -lbz2 -lbrotlidec -lbrotlicommon -lz -logc -lm -o $O/menu.elf
$DEVKITPRO/tools/bin/elf2dol $O/menu.elf $O/menu.dol
${P}size $O/menu.elf
ls -la $O/menu.dol
