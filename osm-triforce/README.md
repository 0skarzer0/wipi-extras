# osm-triforce: el menú en pantalla de WiPi para la Triforce

El menú en pantalla (OSM) de NAOMI, el de [`osm-fotos`](../osm-fotos/README.md) con las fotos de los juegos,
compilado para la Triforce (PowerPC). Lee la misma lista de juegos (`romsinfo.csv` de WiPi), las mismas fotos y los
mismos ajustes. Estudio previo y plan: [docs/menu-triforce.md](../docs/menu-triforce.md).

**Estado (2026-12-19): funciona en Dolphin** (lista de 200 juegos de ejemplo de WiPi, letras, fotos, cursor, sonido,
arranque al azar), y la parte de la Raspberry probada en el PC con una NetDIMM simulada. **Sin probar en placa.**

## Cómo está hecho

El código del menú es el de `osm-fotos/netbootmenu`, sin tocar (salvo que `config.c` deja definir dónde están los
ajustes). Lo que en NAOMI hace libnaomi, aquí lo hace una capa propia:

| Archivo | Qué hace |
|---|---|
| `src/compat/tfnaomi.h` y `src/compat/naomi/*.h` | Las cabeceras de libnaomi que usa el menú, con la misma interfaz |
| `src/tf_gx.c` | Vídeo con GX (640x480 progresivo): rectángulos, sprites y fotos (texturas en bloques 4x4), letras de FreeType en hojas de 256x256 IA8, texto de depuración de 8x8 |
| `src/tf_audio.c` | Mezclador de 4 voces a 48 kHz para los sonidos del menú |
| `src/tf_main.c` | Arranque, lectura de la DIMM por DI, mandos (JVS por SI, como el MAME de Triforce, y mandos de GameCube para Dolphin), reloj, buzón de la NetDIMM y reinicio |
| `src/libnaomi/` | De libnaomi (dominio público): `font.c`, `utf8.c` y el protocolo de mensajes con la Pi (`message.c`, `packet.c`); las cabeceras de los mensajes van en little-endian, como las manda la Pi |
| `tools/assets.py` | Pasa los PNG y sonidos de `netbootmenu` al formato de la Triforce (big-endian) |
| `tools/empaquetar.py` | DOL → imagen de DIMM Type 1 (con las herramientas del MAME de Triforce, que no están en este repo) |
| `tools/menu_data.py` | Añade a la imagen la lista de juegos, los ajustes y las fotos, en big-endian |
| `pi/triforce_menu.py` | En la Pi: hace la lista, manda el menú, atiende sus mensajes y, al elegir, lanza el juego con `wipiloader.py` |
| `pi/csv_triforce.py` | Deja `romsinfo.csv` listo: activa los 5 juegos de Triforce de WiPi y añade el MAME y el F-Zero GX con sus fotos (`pi/imagenes/`) |
| `pi/patch_netdimm_menu.py` | Gancho en `netdimm_menu.py` de WiPi: si la DIMM es `Sega Triforce`, pasa a `triforce_menu.py` |

### Dónde están los datos

En NAOMI, `netdimm_menu.py` mete los ajustes en `0x0D000000` de la memoria. En la Triforce el menú no puede contar
con eso: los datos van **al final de la imagen** y el DOL lleva una marca `OSMTRIF1` (`tf_menu_slot`) seguida de la
posición y el tamaño del bloque (big-endian). `menu_data.py` busca la marca y la rellena; el menú lee el bloque de la
DIMM por DI (la posición en la DIMM es la del fichero). Formato del bloque: cabecera de `menu_data.py`.

### Lo que falta comprobar en la placa

- **Mensajes con la Pi.** En NAOMI van por `peek`/`poke` de la NetDIMM a unos registros falsos (`0xC0DE10`…). En la
  Triforce la NetDIMM pasa los paquetes de red al buzón que ya usa el MAME (paquete `0x07` para reiniciar); la
  hipótesis es que `0x10` (peek) y `0x11` (poke) llegan igual, con la dirección y el dato en `+4`. **Sin
  comprobar.** La línea gris de abajo enseña lo que llega al buzón (`peek`, `poke`, `otros`, primeros bytes) para
  verlo en la primera prueba.
- **Reinicio** al pedir la Pi un juego nuevo (`SYS_HOTRESET`, como el MAME, probado en placa con él).
- **Plan B** si la NetDIMM no deja hablar con el menú o la Triforce no atiende el reinicio (información de foros,
  sin comprobar aquí): con algunos juegos (Mario Kart GP) la Triforce solo acepta una imagen nueva en el logo o en el
  menú de test; se puede reiniciar la placa con un relé desde un GPIO de la Pi (`relaymode` de WiPi) y la NetDIMM
  con pila conserva la imagen. Se citan firmware 4.01/4.02 y puentes JP1 1-2, JP2 1-2, JP3 2-3 en la NetDIMM.

## En la Raspberry

Con la DIMM marcada como **Sega Triforce** en la web de WiPi (página de las DIMM), el menú en pantalla de siempre
pasa a ser este, sin más cambios para el usuario. Por dentro:

1. `netdimm_menu.py` (WiPi) mira el tipo de la DIMM en `dimms.csv`. Si es Triforce, pasa a `triforce_menu.py` con
   los mismos argumentos. Las NAOMI siguen igual.
2. `triforce_menu.py` toma de `romsinfo.csv` los juegos de `Sega Triforce` activos y presentes en la carpeta de ROMs.
   Añade la lista, los ajustes y las fotos (con caché en `/boot/config/osmthumbs-tf`) a `menu-base.bin` y lo manda a
   la NetDIMM.
3. Al elegir un juego llama a `wipiloader.py` con los mismos argumentos que la web (`load.php`). Así se ponen en
   marcha igual el emulador de tarjetas, OpenJVS, OpenFFB, etc.
4. Ajustes del menú en `dm_netboot/.triforce_menu_settings.yaml`; registro en `/var/log/triforce_menu.log`. No hay
   ajustes por juego: son de EEPROM de NAOMI.

Instalación: `menu-base.bin` **no está en el repo**, porque `empaquetar.py` copia el apploader de un juego. Se hace
en el PC (ver abajo), se deja en `osm-triforce/build/` de la copia del repo que se lleva a la Pi, y allí:

```
sudo ./install.sh triforce        # copia el menú y los scripts, y pone el gancho
sudo ./install.sh undo-triforce   # quita solo el gancho
```

`install.sh triforce` también pasa `pi/csv_triforce.py --apply`, que toca las dos copias de `romsinfo.csv`: pone
`enabled = Yes` en F-Zero AX, Mario Kart Arcade GP 1 y 2 y Virtua Striker 2002 y 4. Además añade o completa las
filas `tf-mame2003_triforce.bin.gz` y `tf-fzerogx_triforce.bin.gz`. Solo cambia esas filas y guarda antes una copia
`*.bak_osmtf`. Al final avisa de los juegos sin fichero en `/boot/roms` y de los `tf-*.bin.gz` que no tienen fila
(por si un juego tiene otro nombre de fichero). Sin `--apply` solo enseña lo que haría.

Ojo: `undo-osm` vuelve al `netdimm_menu.py` original y quita también el gancho; después, `install.sh triforce` otra
vez. Sin comprobar todavía: que el lanzador del menú de WiPi (`menulauncher.py`) arranque `netdimm_menu.py` también
para las DIMM de Triforce.

## Pruebas en la placa (en este orden)

1. **Al encender sale el menú y deja elegir juego.** DIMM marcada `Sega Triforce`, `install.sh triforce` y el arranque
   en modo menú como en NAOMI. Si no sale: mirar si `menulauncher.py` lanza `netdimm_menu.py` para esa DIMM y el
   registro `/var/log/triforce_menu.log`.
2. **Al elegir, arranca el juego.** Mirar la línea gris al elegir: si `peek`/`poke` suben, la Pi y el menú se
   hablan; si se quedan a 0, el buzón no recibe los mensajes (hipótesis de `+4` equivocada o la NetDIMM no los pasa).
   Si llega el aviso pero el juego no carga, revisar el reinicio y `/var/log/wipiloader.log`.
   Para Mario Kart Arcade GP 1 y 2: como en la Type 3, hay que desactivar en su menú de test la cámara, el force
   feedback y el lector de tarjetas, o no arrancan (aviso de quienes los pasaron a Type 1, arcade-projects,
   24-dic-2020). Camino en el test: Game Options > Enter Game Test > Camera OFF; opcional, Game Mode "Non Card
   Game". La cuenta atrás de 60 s del juego en red se salta pulsando cualquier botón.
3. **Al apagar y encender vuelve el menú** (`netdimm_menu.py --persistent`, como en NAOMI).
4. **Secundario: cargar otro juego desde la web mientras se juega** a uno de Triforce. Es lo de siempre de WiPi, no
   depende de este menú; con algunos juegos (Mario Kart GP) la Triforce solo lo acepta en el logo o en el menú de
   test; si pasa, probar el relé (`relaymode`).

## Compilar y probar

Hace falta devkitPPC con libogc y los portlibs `ppc-freetype`, `ppc-libpng`, `ppc-bzip2`, `ppc-brotli`, `ppc-zlib`
(aquí, en un chroot de WSL en `~/dkp-root`; ver `hacer.sh`).

```
bash hacer.sh                                              # build/menu.dol
python -I tools/empaquetar.py build/menu.dol build/menu-base.bin
python -I tools/menu_data.py build/menu-base.bin build/menu-prueba.bin \
       --csv romsinfo.csv --images carpeta_de_imagenes --system todos
```

En Dolphin (modo Triforce), con el caché de texturas en "seguro" (`SafeTextureCacheColorSamples = 0` en `GFX.ini`):
si no, Dolphin no ve las letras nuevas que se añaden a una hoja ya usada y faltan letras. En la placa no pasa.
Visto en Dolphin: la primera foto que se carga al arrancar a veces sale cortada por abajo; las siguientes salen
enteras. Parece cosa del caché de texturas de Dolphin; vigilarlo en la placa.
Sin Raspberry, elegir un juego (o el arranque al azar tras un rato) acaba en "Communication Error!", como en NAOMI.

## Agradecimientos

- **DragonMinded (Jennifer Taylor)**: `netbootmenu` y libnaomi (dominio público), de los que sale el menú y el
  protocolo de mensajes.
- **[WiPi Netbooter](https://github.com/chunksin/WiPiNetbooter)** (chunksin): `netdimm_menu.py`, la lista de juegos y
  las fotos.
- **devkitPro** (devkitPPC, libogc) y las bibliotecas FreeType, libpng, zlib, bzip2 y Brotli; fuente DejaVu Sans.
- **Bobby e itslemcy**, con la ayuda de **rtw** y de la rama Triforce de Dolphin: pasaron los juegos de Triforce a la
  Type 1 (los que trae WiPi). `tf_type1.py` toma de su Mario Kart el apploader y el `boot.id` con los que arranca
  en una Type 1 la imagen del menú.
- **cdmn1/triforce-ikrg**: el empaquetador de imágenes netboot de Triforce.
- **[libretro-thumbnails](https://github.com/libretro-thumbnails)**: la pantalla de título de F-Zero GX
  (`pi/imagenes/tf-fzerogx.png`).
