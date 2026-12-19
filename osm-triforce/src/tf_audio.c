/*
 * osm-triforce: efectos de sonido del menu (desplazar, marcar, cambiar). Mezclador minimo: hasta 4 voces de 16 bits
 * mono (big-endian, tools/assets.py las convierte), remuestreadas a 48 kHz y enviadas por DMA del AI en bloques de
 * 10 ms, como el audio del MAME de Triforce.
 */
#include <gccore.h>
#include <string.h>
#include "tf.h"

#define RATE 48000
#define BLOCK 480            /* pares estereo por bloque (10 ms) */
#define NSOUNDS 8
#define NVOICES 4

typedef struct { const s16 *data; u32 len; u32 step; } sound_t;     /* step: 16.16, muestras de origen por muestra */
typedef struct { const sound_t *s; u32 pos; s32 vol; } voice_t;      /* pos: 16.16; vol: 0..256 */

static sound_t sounds[NSOUNDS];
static int nsounds;
static voice_t voices[NVOICES];
static u32 dmabuf[2][BLOCK] __attribute__((aligned(32)));
static int dmacur, started;

static void mix(u32 *out)
{
    for (int i = 0; i < BLOCK; i++) {
        s32 acc = 0;
        for (int v = 0; v < NVOICES; v++) {
            voice_t *vo = &voices[v];
            if (!vo->s) continue;
            u32 idx = vo->pos >> 16;
            if (idx >= vo->s->len) { vo->s = 0; continue; }
            acc += (vo->s->data[idx] * vo->vol) >> 8;
            vo->pos += vo->s->step;
        }
        if (acc > 32767) acc = 32767; else if (acc < -32768) acc = -32768;
        u16 s = (u16)acc;
        out[i] = ((u32)s << 16) | s;
    }
}

static void dma_cb(void)
{
    u32 *b = dmabuf[dmacur];
    mix(b);
    DCFlushRange(b, sizeof(dmabuf[0]));
    AUDIO_InitDMA((u32)b, sizeof(dmabuf[0]));
    dmacur ^= 1;
}

void tf_audio_init(void)
{
    if (started) return;
    started = 1;
    AUDIO_Init(NULL);
    AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
    memset(dmabuf, 0, sizeof(dmabuf));
    DCFlushRange(dmabuf, sizeof(dmabuf));
    AUDIO_RegisterDMACallback(dma_cb);
    AUDIO_InitDMA((u32)dmabuf[0], sizeof(dmabuf[0]));
    dmacur = 1;
    AUDIO_StartDMA();
}

void audio_init() { tf_audio_init(); }

int audio_register_sound(int format, unsigned int samplerate, void *data, unsigned int num_samples)
{
    if (format != AUDIO_FORMAT_16BIT || nsounds >= NSOUNDS || !data) return -1;
    sound_t *s = &sounds[nsounds];
    s->data = data;
    s->len = num_samples;
    s->step = (u32)(((u64)samplerate << 16) / RATE);
    return nsounds++;
}

int audio_play_registered_sound(int sound, uint32_t speakers, float volume)
{
    (void)speakers;
    if (sound < 0 || sound >= nsounds) return -1;
    u32 l = irq_disable();
    int v = 0;
    for (int i = 0; i < NVOICES; i++) if (!voices[i].s) { v = i; break; }
    voices[v].s = &sounds[sound];
    voices[v].pos = 0;
    voices[v].vol = (s32)(volume * 256.0f);
    irq_restore(l);
    return 0;
}
