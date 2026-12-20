# osm-triforce: el menú en pantalla de WiPi para la Triforce

El menú en pantalla (OSM) de NAOMI, el de [`osm-fotos`](../osm-fotos/README.md) con las fotos de los juegos,
compilado para la Triforce (PowerPC). Lee la misma lista de juegos (`romsinfo.csv` de WiPi), las mismas fotos y los
mismos ajustes. Estudio previo y plan: [docs/menu-triforce.md](../docs/menu-triforce.md).

**Estado (2026-12-20): pruebas 1 y 2 superadas en la placa.** Desde la web (On Screen Menu) sale el menú con la
lista y las fotos, se elige juego y la Pi manda el elegido, que arranca (probado con el MAME 2003). Quedan las pruebas
3 (volver al menú al apagar y encender) y 4 (cambiar de juego desde la web en marcha).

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
| `pi/triforce_menu.py` | En la Pi: hace la lista, manda el menú, lee de la DIMM el juego elegido, lo lanza con `wipiloader.py` y avisa al menú para que se reinicie |
| `pi/csv_triforce.py` | Deja `romsinfo.csv` listo: activa los 5 juegos de Triforce de WiPi y añade el MAME y el F-Zero GX con sus fotos (`pi/imagenes/`) |
| `pi/patch_netdimm_progress.py` | Parche en `netdimm.py` de WiPi para la barra de carga (ver "Lo aprendido en la placa") |
| `pi/patch_dimms_php.py` | Parche en `dimms.php` de WiPi: "On-Screen Menu" como juego por defecto también en las DIMM de Triforce |
| `pi/patch_netdimm_menu.py` | Gancho en `netdimm_menu.py` de WiPi: si la DIMM es `Sega Triforce`, pasa a `triforce_menu.py` |

### Dónde están los datos

En NAOMI, `netdimm_menu.py` mete los ajustes en `0x0D000000` de la memoria. En la Triforce el menú no puede contar
con eso: los datos van **al final de la imagen** y el DOL lleva una marca `OSMTRIF1` (`tf_menu_slot`) seguida de la
posición y el tamaño del bloque (big-endian). `menu_data.py` busca la marca y la rellena; el menú lee el bloque de la
DIMM por DI (la posición en la DIMM es la del fichero). Formato del bloque: cabecera de `menu_data.py`.

### Lo aprendido en la placa (2026-12-20)

- **La imagen tiene que ser grande.** Con 2 MB el SegaBoot se queda en "Loading a game program 0%". Rellena con ceros
  hasta 32 MB arranca (`MIN_IMAGE` en `pi/triforce_menu.py`). Las imágenes que ya arrancaban (MAME, Mario Kart) son de
  cientos de MB.
- **Buzón de la NetDIMM.** Los peek/poke de la Pi llegan al buzón (tamaño de la DIMM − 0x700000; con 512 MB,
  0x1F900000) con las órdenes de Sega: 4 = fijar base, 5 = leer 32 bits, 6 = escribir 32 bits (formato sacado de los
  manejadores del grupo 0 de Mario Kart Arcade GP). Tras atender una petición hay que poner a cero su casilla, como
  Sega. **Pero la NetDIMM no recoge la respuesta** escrita en +0x20 (la Pi la lee intacta con `receive_chunk`), y cada
  peek tarda 15-28 s y devuelve 0. Tampoco llega la orden 7 de reinicio al mandar otro juego (sí con el MAME). Falta
  algún paso del protocolo de Sega que no se ha encontrado. NetDIMM con firmware 3.17.
- **Por eso el menú no habla con la Pi por el buzón** (`src/libnaomi/message.c`, "Pi local"): se contesta a sí mismo lo
  que contestaría la Pi y deja en la DIMM, 4 KB por debajo del buzón (0x1F8FF000), dos registros de 0x80 bytes en
  big-endian: +0x00 ajustes y +0x80 juego elegido (`"TFM1"`, número del envío, contador, tipo, juego, 64 bytes de
  ajustes; ver `tf_host_post` en `src/tf_main.c`). La Pi los lee con `receive_chunk`. El número del envío lo pone la
  Pi en los bytes 60-63 de los ajustes (libres en `config_t`), para no hacer caso de restos de otra vez.
  Tipos: 1 juego elegido (+0x80), 2 ajustes (+0x00), 3 aviso de vida (+0x00, una vez, en cuanto el menú encuentra
  el buzón).
- **Reinicio:** al acabar el envío del juego (WiPi escribe `COMPLETE` en `/var/log/progress_IP`) la Pi escribe
  `"TFGO"` + el número del envío en +0x100 de esa zona con `send_chunk`; el menú la mira cuatro veces por segundo
  mientras espera y se reinicia con `SYS_HOTRESET`. El SegaBoot carga el juego nuevo.
- **Barra de carga** (como en NAOMI): mientras WiPi manda el juego, su `netdimm.py`, parcheado por
  `pi/patch_netdimm_progress.py` (lo hace `install.sh triforce`), escribe por la misma conexión del envío `"TFPR"` +
  número del envío + % en +0x110 de esa zona, uno por cada 1 %. Solo lo hace si `triforce_menu.py` ha dejado
  `/run/tfmenu_progress_IP`; si no, `netdimm.py` hace lo de siempre. El menú lo pasa a su pantalla "Loading game..."
  (`LOAD_PROGRESS` y `scratch1`, en `src/libnaomi/message.c`). Probada en la placa el 2026-12-20
  (Mario Kart en marcha → On Screen Menu → MAME).
- **Al encender, la NetDIMM conserva la imagen y la Triforce arranca sola lo que tenga** (2026-12-21, prueba 3): tras
  "Initializing media board" arranca el juego o el menú que hubiera en la DIMM; el error 31 solo sale con la DIMM
  vacía. Lo que salió mal, por orden:
  1. La Pi mandaba el menú en cuanto la NetDIMM contestaba (puerto 10703), con la Triforce aún arrancando el que ya
     tenía: pantalla negra.
  2. Esperando 30 s y vigilando el aviso de vida, el menú (con el aviso, registro tipo 3) volvía a mandarse si no lo
     veía; pero **un menú ya en marcha, o caído, no se reinicia con la orden de la NetDIMM** (la orden 7 no le llega:
     por eso existe TFGO), así que los reenvíos no servían, y si se apagaba a mitad de uno la DIMM quedaba con un menú
     a medias.
  3. Con 120 s, al encender arrancó ese menú a medias y se cayó en FreeType ("Exception (ISI)", PC 0x00009030,
     `FT_Load_Glyph` desde `font_get_text_metrics`): la fuente estaba cortada.

  Arreglo (`pi/triforce_menu.py`): recién encendida (la Pi con menos de 10 min encendida, o tras apagar el mueble),
  a los 30 s (`ADOPT_WAIT`) la Pi lee el principio de la DIMM. Si es el menú (marca `OSMTRIF1`), **no manda nada**:
  saca de la DIMM su número de envío y su lista de juegos, borra la elección y TFGO viejos de la zona de avisos y
  espera la elección de ese menú (traduciendo el índice a los juegos actuales por nombre y serie). Si la DIMM tiene
  otra cosa, manda el menú a los 120 s (`SETTLE_WAIT`); un juego que sepa reiniciarse por el buzón (Mario Kart, MAME)
  pasa al menú. Nunca se reenvía por falta del aviso de vida (`MAX_RESENDS = 0`); el aviso solo queda en el
  registro ("El menu esta en marcha").
  4. Adoptado así, el menú también se cayó en FreeType (intérprete de TrueType, `Ins_IP`) con la imagen entera.
     **Causa de fondo:** la memoria de la NetDIMM es RAM normal; al apagar conserva casi todo, pero con bits cambiados
     (por eso la cabecera y el número se leían bien y la fuente, lo más grande, salía mal). Los juegos van con CRC y
     al encender no lo pasan: **error 31**. El menú iba sin CRC (`disable_crc_check=True`, como en NAOMI) y la
     Triforce arrancaba la imagen estropeada.

  Arreglo final: el menú se manda **con CRC**, y al encender la Pi pregunta a la NetDIMM el estado del CRC
  (`info().game_crc_status`) hasta que deja de ser CHECKING (180 s como mucho). INVALID / BAD_MEMORY = error 31 en
  pantalla: manda el menú a los 5 s (lo que se hacía a mano). VALID: la imagen está bien y la Triforce la arranca;
  si es el menú lo adopta, si es un juego manda el menú a los 120 s. DISABLED (imagen sin CRC, de antes): como un
  juego. **Probado en la placa (2026-12-21):** la primera vez, con el menú viejo sin CRC en la DIMM, pantalla negra
  (esperado: la Pi manda el nuevo, pero el colgado no se reinicia); al apagar y encender otra vez: "Testing game",
  error 31 (la Pi lee CHECKING y luego INVALID a los 2 s de contestar la NetDIMM), "Loading" (la Pi manda el menú a
  los 5 s), "Testing" (ahora el CRC pasa) y el menú, que deja su aviso de vida. **Prueba 3 superada.**
  5. **Pero con el menú con CRC no se puede lanzar un juego desde él** (2026-12-21, F-Zero): el envío de WiPi se queda
     parado tras 160 KB y la NetDIMM deja de contestar hasta apagar. Con un juego con CRC en marcha la NetDIMM parece
     esperar a que el juego le dé paso (la misma orden del buzón que al menú no le llega).

  **Arreglo definitivo: el menú se comprueba a sí mismo.** Vuelve a ir sin CRC de la NetDIMM. `menu_data.build`
  rellena la imagen hasta múltiplo de 32 y escribe detrás de la marca `OSMTRIF1` (palabras 4 a 6) el tamaño, el
  CRC32 de la imagen (con esas dos palabras a cero) y la posición de la marca. Al arrancar, el menú lee su imagen de
  la DIMM y la suma; si no cuadra no dibuja nada (pantalla de texto "Imagen del menu danada") y espera un TFGO. Cada
  segundo escribe un latido en +0x180 de la zona de avisos (`TFHB` + número + contador + estado: 0 bien,
  1 estropeada, 2 sin suma). Al encender, la Pi: error 31 → manda el menú a los 5 s; si en la DIMM está el menú,
  espera a que el contador del latido cambie (lo que quedó del arranque anterior no cambia) y, si está bien, lo
  adopta; si está estropeado o no da señales en 60 s, manda otro y escribe TFGO con el número del viejo; si no es el
  menú, lo manda a los 120 s. Probado en Dolphin (imagen buena → menú; un bit cambiado → pantalla de "dañada") y
  con la NetDIMM falsa; **en la placa, pendiente**. Si el menú estropeado se cuelga antes de comprobarse (el fallo
  cae en su propio código), no hay remedio por red: apagar y encender.

  Ojo: WiPi manda los juegos sin CRC (`wipiloader.py`, `netdimm_send --disable-crc`); si se apaga con un juego en la
  DIMM, al encender puede arrancarlo estropeado en vez de dar error 31 (sin probar). La Pi manda el menú a los 120 s,
  y solo pasa al menú si el juego sabe reiniciarse por el buzón y no se ha colgado.
- **Tras un cuelgue**, apagar y encender solo la Triforce deja pantalla negra después de "Initializing media board";
  reiniciando a la vez la Pi y la Triforce sale el error 31 (NetDIMM sin juego) y todo vuelve a ir. Sin investigar.
- El error 31 ("This game is not acceptable by main board") al encender sin juego por defecto es normal.
- **Mario Kart Arcade GP cambia la IP de la NetDIMM a 192.168.29.150** al arrancar, aunque LINK esté en OFF, y la
  web dice "No dimms available". Arreglo sin tocar el juego: `sudo ./install.sh dimm-alias` instala un servicio
  (`pi/dimm_alias.sh`) que da a la Pi la dirección 192.168.29.1 en el cable y, mientras la NetDIMM conteste en
  192.168.29.150, redirige allí lo que vaya a 10.0.0.3 (iptables). La web, el wipiloader y el menú no se enteran.
  Probado el 2026-12-20: con Mario Kart en marcha la Pi lee la NetDIMM por 10.0.0.3.
- **Mario Kart E20 (Wheel error):** se quita en su menú de test, Game Options: STEERING POWER OFF y CAMERA OFF (con
  GAME MODE NON CARD GAME). Se conserva tras cargar el MAME, pero **no tras otro juego de Sega**: después de F-Zero AX vuelve el E20 (2026-12-20).
  Resuelto con el parche de [mkgp-triforce](https://github.com/0skarzer0/mkgp-triforce) (`parchear_mkgp1.py`,
  probado en placa el 2026-12-20): sin E20, sin cambio de IP (ya no hace falta `dimm-alias` para Mario Kart), sin la
  espera de LINK PCB ID, free play forzado, START y palanca = ITEM/CANCEL y luz de START. Receta completa allí.
- **Prueba 4 superada con Mario Kart:** con el juego en marcha, On Screen Menu desde la web lo reinicia en el menú.
- Plan B si hiciera falta (información de foros, sin comprobar aquí): reiniciar la placa con un relé desde un GPIO de
  la Pi (`relaymode` de WiPi); se citan firmware 4.01/4.02 y puentes JP1 1-2, JP2 1-2, JP3 2-3 en la NetDIMM.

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

1. **Sale el menú y deja elegir juego.** Superada (2026-12-20), lanzándolo desde la web: On Screen Menu → la DIMM de
   la Triforce. La línea gris de abajo enseña el buzón y `avisos` (veces que el menú ha escrito en la DIMM). Registro
   de la Pi: `/var/log/triforce_menu.log`.
2. **Al elegir, arranca el juego.** Superada con el MAME 2003 (2026-12-20). El envío del MAME tarda alrededor de un
   minuto; mientras, el menú dice "Loading game...".
   Para Mario Kart Arcade GP 1 y 2: como en la Type 3, hay que desactivar en su menú de test la cámara, el force
   feedback y el lector de tarjetas, o no arrancan (aviso de quienes los pasaron a Type 1, arcade-projects,
   24-dic-2020). Camino en el test: Game Options > Enter Game Test > Camera OFF; opcional, Game Mode "Non Card
   Game". La cuenta atrás de 60 s del juego en red se salta pulsando cualquier botón. Con el parche de
   [mkgp-triforce](https://github.com/0skarzer0/mkgp-triforce) (Mario Kart GP 1) nada de esto hace falta.
3. **Al apagar y encender vuelve el menú** (`netdimm_menu.py --persistent`, como en NAOMI). Superada el 2026-12-21
   con el menú con CRC, pero eso impedía lanzar juegos desde él; rehecha con la suma propia del menú, **pendiente en
   la placa** (ver "Lo aprendido en la placa"). Hace falta poner el menú
   como juego por defecto de la DIMM: la web de WiPi (`dimms.php`) solo ofrecía "On-Screen Menu" a las DIMM "Sega
   Naomi"; `install.sh triforce` la parchea (`pi/patch_dimms_php.py`) para que salga también en "Sega Triforce". El
   resto ya valía: `singleboot.py` lanza `menulauncher.py` al arrancar la Pi, y para que el menú vuelva al encender
   solo la Triforce, en Options, **OSM Mode = replay** (`--persistent`).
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
