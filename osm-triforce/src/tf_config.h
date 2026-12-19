/* osm-triforce: se incluye a la fuerza al compilar osm-fotos/netbootmenu/config.c (-include). Los ajustes no estan
 * en 0x0D000000 como en NAOMI, sino en RAM, leidos de la DIMM al arrancar (tf_main.c, load_config). */
#include <stdint.h>
extern uint8_t *tf_config_ram;
#define CONFIG_MEMORY_LOCATION ((uint32_t)tf_config_ram)
