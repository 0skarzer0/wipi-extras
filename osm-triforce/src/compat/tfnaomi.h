/*
 * osm-triforce: lo que el menu de NAOMI (osm-fotos/netbootmenu) usa de libnaomi, para compilarlo en la Triforce con
 * libogc. Mismas firmas que libnaomi (DragonMinded, dominio publico); la implementacion esta en src/tf_*.c.
 * Todas las cabeceras de compat/naomi/ incluyen esta.
 */
#ifndef TFNAOMI_H
#define TFNAOMI_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* ---- color.h */
typedef struct { uint8_t r, g, b, a; } color_t;
color_t rgb(unsigned int r, unsigned int g, unsigned int b);
color_t rgba(unsigned int r, unsigned int g, unsigned int b, unsigned int a);

/* ---- video.h: pantalla de 640x480, 31 kHz */
#define VIDEO_COLOR_1555 2
#define VIDEO_COLOR_8888 4
void video_init(int colordepth);
void video_display_on_vblank();
void video_set_background_color(color_t color);
unsigned int video_width();
unsigned int video_height();
unsigned int video_is_vertical();
void video_draw_debug_text(int x, int y, color_t color, const char * const msg, ...);

/* ---- ta.h: poligonos con o sin textura, en el orden en que se piden */
#define TA_CMD_POLYGON_TYPE_OPAQUE      0x00000000
#define TA_CMD_POLYGON_TYPE_TRANSPARENT 0x02000000
#define TA_TEXTUREMODE_ARGB1555 (0 << 27)
#define TA_TEXTUREMODE_RGB565   (1 << 27)
#define TA_TEXTUREMODE_ARGB4444 (2 << 27)

typedef struct { float x, y, z; } vertex_t;
typedef struct { float x, y, z, u, v; } textured_vertex_t;
typedef struct { float u, v; } uv_t;

typedef struct
{
    void *vram_location;     /* tf_vram_t * (ver tf.h) */
    uint32_t texture_mode;
    uint32_t uvsize;
    int vram_owned;
    int width;
    int height;
} texture_description_t;

void ta_commit_begin();
void ta_commit_end();
void ta_render();
void ta_set_background_color(color_t color);
void *ta_texture_malloc(int uvsize, int bitsize);
void ta_texture_free(void *vram);
int ta_texture_load(void *offset, int uvsize, int bitsize, void *data);
texture_description_t *ta_texture_desc_direct(void *offset, int uvsize, uint32_t mode);
texture_description_t *ta_texture_desc_malloc_direct(int uvsize, void *data, uint32_t mode);
void ta_texture_desc_free(texture_description_t *desc);
void ta_fill_box(uint32_t type, vertex_t *verticies, color_t color);
void ta_draw_quad(uint32_t type, textured_vertex_t *verticies, texture_description_t *texture);
void ta_draw_quad_uv(uint32_t type, vertex_t *verticies, uv_t *texcoords, texture_description_t *texture);

/* ---- font.h (font.c de libnaomi tal cual) y ta-freetype.h */
#define FONT_CACHE_SIZE 4096
#define MAX_FALLBACK_SIZE 10
typedef struct
{
    void **faces;
    unsigned int lineheight;
    void **cache;
    unsigned int cachesize;
    unsigned int cacheloc;
} font_t;
typedef struct { unsigned int width; unsigned int height; } font_metrics_t;
font_t *font_add(void *buffer, unsigned int size);
void font_discard(font_t *fontface);
int font_add_fallback(font_t *fontface, void *buffer, unsigned int size);
int font_set_size(font_t *fontface, unsigned int size);
font_metrics_t font_get_character_metrics(font_t *fontface, int ch);
font_metrics_t font_get_text_metrics(font_t *fontface, const char *msg, ...);
int ta_draw_character(int x, int y, font_t *fontface, color_t color, int ch);
int ta_draw_text(int x, int y, font_t *fontface, color_t color, const char * const msg, ...);

/* ---- maple.h: JVS de la placa base (y mando de GameCube para probar en Dolphin) */
typedef struct player_buttons
{
    uint8_t service, start, up, down, left, right;
    uint8_t button1, button2, button3, button4, button5, button6;
    uint8_t analog1, analog2, analog3, analog4;
} player_buttons_t;
typedef struct jvs_buttons
{
    uint8_t dip1, dip2, dip3, dip4;
    uint8_t psw1, psw2;
    uint8_t test;
    player_buttons_t player1;
    player_buttons_t player2;
} jvs_buttons_t;
void maple_poll_buttons();
jvs_buttons_t maple_buttons_pressed();
jvs_buttons_t maple_buttons_held();
jvs_buttons_t maple_buttons_released();

/* ---- eeprom.h: la Triforce no tiene la EEPROM de NAOMI; los ajustes del menu los guarda la Pi */
typedef struct eeprom_system
{
    uint8_t serial[4];
    unsigned int attract_sounds;
    unsigned int monitor_orientation;
    unsigned int players;
    unsigned int chute_setting;
    unsigned int coin_assignment;
    unsigned int coins_per_credit;
    unsigned int chute_1_multiplier;
    unsigned int chute_2_multiplier;
    unsigned int bonus_coin;
    unsigned int sequences[8];
} eeprom_system_t;
typedef struct eeprom_game
{
    unsigned int size;
    uint8_t data[128];
} eeprom_game_t;
typedef struct eeprom
{
    eeprom_system_t system;
    eeprom_game_t game;
} eeprom_t;
int eeprom_read(eeprom_t *eeprom);
int eeprom_write(eeprom_t *eeprom);

/* ---- timer.h (microsegundos) */
int timer_start(uint32_t microseconds);
void timer_stop(int timer);
uint32_t timer_left(int timer);
int profile_start();
uint64_t profile_end(int profile);

/* ---- audio.h: efectos de 16 bits mono */
#define AUDIO_FORMAT_8BIT 0
#define AUDIO_FORMAT_16BIT 1
#define SPEAKER_LEFT 1
#define SPEAKER_RIGHT 2
void audio_init();
int audio_register_sound(int format, unsigned int samplerate, void *data, unsigned int num_samples);
int audio_play_registered_sound(int sound, uint32_t speakers, float volume);

/* ---- cart.h: lectura de la imagen en la DIMM (desplazamiento = posicion en el fichero de la imagen) */
void cart_read(void *dst, uint32_t src, unsigned int len);

/* ---- system.h, rtc.h */
void enter_test_mode();
uint32_t rtc_get();

/* ---- interrupt.h, dimmcomms.h (para message.c y packet.c) */
uint32_t irq_disable();
void irq_restore(uint32_t old);
typedef uint32_t (*peek_call_t)(unsigned int address, int size);
typedef void (*poke_call_t)(unsigned int address, int size, uint32_t data);
void dimm_comms_attach_hooks(peek_call_t peek_hook, poke_call_t poke_hook);
void dimm_comms_detach_hooks();

/* ---- irqinternal.h (font.c): error fatal en pantalla */
void _irq_display_invariant(char *msg, char *failure, ...);

#ifdef __cplusplus
}
#endif

#endif
