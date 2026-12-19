# Menú en pantalla (OSM) para Triforce: estudio previo

Idea: que el WiPi lance en una Triforce un menú como el de NAOMI (`osm-fotos/`), con la foto de cada juego, leyendo
el mismo `romsinfo.csv`. Desde la web sería transparente: si la DIMM es NAOMI sale el menú de siempre; si es
Triforce, el nuevo. Estado: **solo estudio** (2026-12-19), sin código ni pruebas en placa.

El trabajo con la Triforce (MAME, F-Zero GX, Mario Kart, reinicio por el buzón de la NetDIMM) está en
[triforce-crazytaxi](https://github.com/0skarzer0/triforce-crazytaxi) y sus repositorios.

## Lo que hace hoy el WiPi (leído en el código)

Fuentes: `netdimm_menu.py` instalado en la Pi (copia guardada el 2026-11-19, la del repositorio de WiPi en GitHub es
de 2023 y no trae `dm_netboot` ni `menulauncher.py`), `dimms.php` de WiPi y netboot/libnaomi de DragonMinded
(copias `ArcadeHustle/netboot` `2008fa7` y `sega-dreamcast/libnaomi`).

- **Tipo de cada DIMM:** `/var/www/html/csv/dimms.csv`, una fila por DIMM: nombre, IP, tipo (`Sega Naomi`,
  `Sega Naomi2`, `Sega Chihiro`, `Sega Triforce`) y, en la versión instalada, el interruptor de OpenJVS
  (`netdimm_menu.py` lee la IP en la columna 1 y OpenJVS en la 3). Falta confirmar en la Pi que el tipo sigue en la
  columna 2.
- **Juegos del menú:** `netdimm_menu.py` lee `romsinfo.csv` y se queda con los que tienen la columna 0 (sistema) con
  `Naomi` o `Atomiswave`, la columna 12 a `Yes` y el fichero en el directorio de ROMs. Los Triforce
  (`"Sega Triforce"`) quedan fuera por el sistema; ya tienen foto en la columna 2 (`fz.png`, `mkgp.png`...).
- **Lista que recibe el menú:** se añade a la imagen del menú como sección en `0x0D000000` (cabecera de ajustes +
  128 bytes de nombre, 4 de serie y 4 de índice por juego). `osm-fotos` añade las fotos al final de la imagen.
- **Con una DIMM Triforce, hoy:** el script no mira el tipo; mandaría el menú de NAOMI, que la Triforce no puede
  ejecutar (es código SH-4). Sin comprobar qué hace `menulauncher.py` en ese caso.

## Cómo habla el menú de NAOMI con la Pi

- La Pi usa `peek`/`poke` de netboot sobre unas direcciones ficticias: `0xC0DE10` datos, `0xC0DE20`/`0xC0DE30`
  estado de envío y recepción, `0xC0DE40` configuración, `0xC0DE50`/`0xC0DE60` auxiliares (el de progreso de carga).
  Encima va el protocolo de paquetes y mensajes de libnaomi (`message.py` en la Pi, `packet.c`/`message.c` en el menú),
  con la elección de juego como `MESSAGE_SELECTION`.
- **No es memoria:** cada `peek`/`poke` es un paquete de red de la Pi a la NetDIMM (id `0x10` peek con dirección y
  tamaño, respuesta de 8 bytes con éxito y valor; id `0x11` poke con dirección, tamaño y valor). En NAOMI la NetDIMM lo
  pasa a la placa por los registros del cartucho (`0xA05F703C`...) con una interrupción, y libnaomi
  (`dimmcomms.c`) lo contesta llamando a `peek_memory`/`poke_memory` de `packet.c`.
- netboot avisa en un comentario de que el firmware 3.17 de la NetDIMM trata peek/poke distinto si el sistema no es
  NAOMI (Triforce/Chihiro).

## Lo que ya sabemos de Triforce que encaja

El buzón de la NetDIMM (tamaño de la DIMM − 7 MB, consultado con el comando DI `0xAB` y leído con `0xA8`; detalles en
mame2003-triforce y en `fzpad.c` de fzerogx-triforce) recibe **los mismos paquetes de red que manda la Pi**: el byte 2
de la cabecera es el id del paquete. El `7` que hace reiniciar es el `0x07` de netboot (`exchange_host_mode`) y el que
llega cada 5 minutos con timehack es el `0x17`. La respuesta va en `+0x20` con el bit `0x80` del byte 3.

Así que, casi seguro, un `peek`/`poke` de la Pi a una DIMM Triforce llega al buzón como paquete `0x10`/`0x11`, y el
menú puede contestarlo allí con el mismo protocolo de libnaomi. Si es así, **el script de la Pi y su protocolo valen
tal cual**. La otra posibilidad (que el firmware conteste él solo leyendo la memoria de la DIMM) también serviría:
el menú leería y escribiría esa zona por DI.

Dolphin no emula la parte de red de la NetDIMM (no hay peek/poke ni buzón en `AMMediaboard.cpp`): el diálogo con la
Pi solo se puede probar en la placa. En Dolphin sí se puede probar el menú (vídeo, mandos, fotos).

## Plan

1. **Prueba en placa (sin código nuevo, o casi):** con el MAME en marcha, `peek` y `poke` desde la Pi a
   `0xC0DE40` y ver qué llega al buzón (el MAME ya lo consulta; añadir que enseñe en pantalla los paquetes que no
   sean el `0x07`) y qué devuelve el `peek`. También ver si Mario Kart tiene manejador para `0x10`/`0x11` en su tabla
   del buzón (grupo 0).
2. **Menú en la Triforce:** el `netbootmenu` de `osm-fotos` (unas 3.200 líneas de C) compilado para PowerPC con
   devkitPPC/libogc, con una capa que sustituya lo de libnaomi por lo del frontend del MAME: vídeo GX, JVS por SI,
   lectura de la DIMM por DI (sección de ajustes y fotos), buzón para los peek/poke y para el reinicio, ajustes sin
   EEPROM. Probar en Dolphin.
   **Hecho (2026-12-19): [`osm-triforce/`](../osm-triforce/README.md), funciona en Dolphin; sin probar en placa.**
3. **Pi:** parche para `menulauncher.py`/`netdimm_menu.py`: leer el tipo de la DIMM en `dimms.csv`; si es
   `Sega Triforce`, mandar el menú de Triforce y filtrar `romsinfo.csv` por ese sistema. NAOMI sigue igual. Con
   `install.sh` y deshacer, como `osm`.
   **Hecho (2026-12-19): `install.sh triforce`; probado en el PC con NetDIMM simulada, sin probar en la Pi.**
4. Fotos y modo attract como en NAOMI.
