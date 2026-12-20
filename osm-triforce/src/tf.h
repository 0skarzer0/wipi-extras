/* osm-triforce: piezas internas de la plataforma (Triforce con libogc). */
#ifndef TF_H
#define TF_H

#include <gccore.h>
#include <stdint.h>
#include "compat/tfnaomi.h"

/* "VRAM" de una textura: buffer en el formato de GX (bloques de 4x4), creado por ta_texture_malloc() */
typedef struct
{
    void *data;          /* 32 bytes de alineacion */
    int size;            /* lado en pixeles (cuadrada) */
    uint32_t mode;       /* TA_TEXTUREMODE_* con que se carga; o TF_MODE_IA8 para las letras */
    GXTexObj obj;
    int ready;
} tf_vram_t;
#define TF_MODE_IA8 0xFFFFFFFFu

/* tf_main.c */
extern GXRModeObj *tf_rmode;
extern uint8_t *tf_config_ram;
int tf_host_post(unsigned int kind, unsigned int index, const void *cfg64);   /* tf_main.c: avisos a la Pi por la DIMM */
void tf_di_lock(void);
void tf_di_unlock(void);
void tf_input_poll(void);           /* una vez por cuadro (video_display_on_vblank) */
void tf_reboot(const char *why);    /* vuelve a SegaBoot, que carga lo que haya en la DIMM */
void tf_diag_line(char *out, int cap);
extern int tf_diag_show;

/* tf_gx.c */
void tf_gx_init(void);
void tf_vram_init_obj(tf_vram_t *v);
void tf_draw_debug_line(int x, int y, color_t color, const char *text);

/* tf_audio.c */
void tf_audio_init(void);

#endif
