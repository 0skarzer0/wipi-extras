# Tarjetas de Initial D en ficheros, con WiPi Netbooter

Initial D (NAOMI 2) guarda el progreso del jugador en una tarjeta magnética. Aquí no hace falta lector: la imagen del
juego lleva un lector virtual dentro, el juego cree que habla con un lector de verdad y la tarjeta vive en un fichero
junto a la imagen.

```
/boot/roms/initiald_exp_reva_vcard.bin.gz   la imagen, con el lector virtual (naomi-ct-patches, card-reader/)
/boot/roms/initiald_exp_reva_vcard.card     su tarjeta (207 bytes: 3 pistas de 69, el formato de YACardEmu)
```

Si no hay `.card`, el juego arranca sin tarjeta y ofrece una nueva; al expulsarla se crea el fichero. El `.card` se
puede copiar, guardar como copia de seguridad o cambiar por otro.

## Cómo funciona

- **Al cargar el juego**, `vcard_pi.py send` hace lo mismo que `netdimm_send` y, de paso, mete el `.card` en la imagen.
- **Mientras se juega**, `vcard_pi.py watch` se queda vigilando. Cuando el juego escribe o expulsa la tarjeta, la lee
  por la NetDIMM y actualiza el fichero (tarda unos segundos).
- **Al cargar otro juego**, mira la tarjeta una última vez antes de enviarlo.

Registro: `/var/log/vcard.log` (se pierde al reiniciar la Pi).

## Instalación

En la Raspberry, desde la raíz de este repo: `sudo ./install.sh vcard`.

- Copia `vcard_pi.py` a `/sbin/piforce/`.
- Cambia en `/sbin/piforce/wipiloader.py` las líneas que envían el juego (`patch_wipiloader.py`). Guarda una copia del
  fichero anterior en `wipiloader.py.orig_vcard`.
- Vale para el `wipiloader.py` original y para el que ya cambió `install.sh vmu`. Si se quieren las dos cosas, primero
  `vmu` y luego `vcard` (`install.sh all` lo hace en ese orden).
- Las imágenes que no son `*_vcard*` se envían exactamente como antes.

La imagen se hace en el PC con `naomi-ct-patches/card-reader/make_image.py`. Los juegos admitidos son los de su lista
`GAMES`.

## Estado

- **Initial D Arcade Stage (Export, Rev A):** crear, guardar, leer y actualizar la tarjeta, probado en placa
  (2026-12-08). Se cargó con `vcard_pi.py send` por SSH.
- **Carga desde la web del WiPi (`wipiloader.py`):** hecha y probada en el PC con un `wipiloader.py` simulado. Falta
  probarla en la Pi.
- **Carga desde el menú en pantalla (`netdimm_menu`):** sin hacer. Ese menú envía el juego él mismo, sin pasar por
  `wipiloader.py`, así que un juego `_vcard` cargado desde ahí arranca sin tarjeta.
- **Initial D Ver. 2 y Ver. 3:** en estudio.
