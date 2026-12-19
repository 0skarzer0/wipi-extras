# osm-triforce: el menú en pantalla de WiPi para la Triforce

El menú en pantalla (OSM) de NAOMI, el de [`osm-fotos`](../osm-fotos/README.md) con las fotos de los juegos,
compilado para la Triforce (PowerPC). Lee la misma lista de juegos (`romsinfo.csv` de WiPi), las mismas fotos y los
mismos ajustes. Estudio previo y plan: [docs/menu-triforce.md](../docs/menu-triforce.md).

**Estado (2026-12-19): funciona en Dolphin** (lista de 200 juegos de ejemplo de WiPi, letras, fotos, cursor, sonido,
arranque al azar). **Sin probar en placa.** Falta la parte de la Raspberry (paso 3 del plan).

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
| `tools/menu_data.py` | Añade a la imagen la lista de juegos, los ajustes y las fotos, en big-endian; base del parche de la Pi |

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
Sin Raspberry, elegir un juego (o el arranque al azar tras un rato) acaba en "Communication Error!", como en NAOMI.

## Agradecimientos

- **DragonMinded (Jennifer Taylor)**: `netbootmenu` y libnaomi (dominio público), de los que sale el menú y el
  protocolo de mensajes.
- **[WiPi Netbooter](https://github.com/chunksin/WiPiNetbooter)** (chunksin): `netdimm_menu.py`, la lista de juegos y
  las fotos.
- **devkitPro** (devkitPPC, libogc) y las bibliotecas FreeType, libpng, zlib, bzip2 y Brotli; fuente DejaVu Sans.
- **cdmn1/triforce-ikrg**: el empaquetador de imágenes netboot de Triforce.
