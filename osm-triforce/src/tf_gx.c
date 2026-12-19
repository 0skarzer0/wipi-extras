/*
 * osm-triforce: video del menu con GX. Sustituye lo que el menu usa del TA de NAOMI: rectangulos de color, cuadros
 * con textura (sprites y fotos), letras de FreeType (font.c de libnaomi, con su cache en texturas de 256x256) y el
 * texto de depuracion de 8x8. Se dibuja en el orden en que se pide, con mezcla por alfa, en 640x480.
 */
#include <gccore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <malloc.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include "tf.h"
#include "libnaomi/font-internal.h"
#include "libnaomi/debugfont.h"

GXRModeObj *tf_rmode;
static void *xfb[2];
static int xfb_cur;
static void *gp_fifo;
static GXColor bg = { 0, 0, 0, 0xFF };

color_t rgb(unsigned int r, unsigned int g, unsigned int b) { color_t c = { r, g, b, 255 }; return c; }
color_t rgba(unsigned int r, unsigned int g, unsigned int b, unsigned int a) { color_t c = { r, g, b, a }; return c; }

unsigned int video_width() { return 640; }
unsigned int video_height() { return 480; }
unsigned int video_is_vertical() { return 0; }

void tf_gx_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    VIDEO_Init();
    tf_rmode = &TVNtsc480Prog;   /* el monitor del mueble es de 31 kHz */
    for (int i = 0; i < 2; i++) {
        xfb[i] = MEM_K0_TO_K1(SYS_AllocateFramebuffer(tf_rmode));
        memset(xfb[i], 0, VIDEO_GetFrameBufferSize(tf_rmode));
    }
    VIDEO_Configure(tf_rmode);
    VIDEO_SetNextFramebuffer(xfb[0]);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    VIDEO_WaitVSync();

    gp_fifo = memalign(32, 256 * 1024);
    memset(gp_fifo, 0, 256 * 1024);
    GX_Init(gp_fifo, 256 * 1024);
    GX_SetCopyClear(bg, 0x00FFFFFF);
    GX_SetViewport(0, 0, tf_rmode->fbWidth, tf_rmode->efbHeight, 0, 1);
    f32 yscale = GX_GetYScaleFactor(tf_rmode->efbHeight, tf_rmode->xfbHeight);
    u32 xfbh = GX_SetDispCopyYScale(yscale);
    GX_SetScissor(0, 0, tf_rmode->fbWidth, tf_rmode->efbHeight);
    GX_SetDispCopySrc(0, 0, tf_rmode->fbWidth, tf_rmode->efbHeight);
    GX_SetDispCopyDst(tf_rmode->fbWidth, xfbh);
    GX_SetCopyFilter(tf_rmode->aa, tf_rmode->sample_pattern, GX_TRUE, tf_rmode->vfilter);
    GX_SetFieldMode(tf_rmode->field_rendering, ((tf_rmode->viHeight == 2 * tf_rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE));
    GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetCullMode(GX_CULL_NONE);
    GX_SetDispCopyGamma(GX_GM_1_0);

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XY, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GX_SetNumChans(1);
    GX_SetChanCtrl(GX_COLOR0A0, GX_DISABLE, GX_SRC_REG, GX_SRC_VTX, GX_LIGHTNULL, GX_DF_NONE, GX_AF_NONE);
    GX_SetNumTexGens(1);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    GX_SetNumTevStages(1);
    GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
    GX_SetAlphaUpdate(GX_FALSE);
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);

    /* pixeles de pantalla: (0,0) arriba a la izquierda */
    Mtx44 p; Mtx m;
    guOrtho(p, 0, 480, 0, 640, 0, 10);
    GX_LoadProjectionMtx(p, GX_ORTHOGRAPHIC);
    guMtxIdentity(m);
    GX_LoadPosMtxImm(m, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
}

void video_init(int colordepth) { (void)colordepth; tf_gx_init(); }

void video_set_background_color(color_t c)
{
    bg.r = c.r; bg.g = c.g; bg.b = c.b; bg.a = 0xFF;
    GX_SetCopyClear(bg, 0x00FFFFFF);
}
void ta_set_background_color(color_t c) { video_set_background_color(c); }

/* ---------------------------------------------------------------- estado de TEV */
static int tev_tex = -1;
static GXTexObj *tev_obj;
static void use_color(void)
{
    if (tev_tex == 0) return;
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORDNULL, GX_TEXMAP_NULL, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_PASSCLR);
    tev_tex = 0;
}
static void use_texture(GXTexObj *obj)
{
    if (tev_tex != 1) {
        GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
        GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
        tev_tex = 1;
        tev_obj = 0;
    }
    if (obj != tev_obj) { GX_LoadTexObj(obj, GX_TEXMAP0); tev_obj = obj; }
}

static void quad(const float xy[4][2], const float uv[4][2], color_t c)
{
    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    for (int i = 0; i < 4; i++) {
        GX_Position2f32(xy[i][0], xy[i][1]);
        GX_Color4u8(c.r, c.g, c.b, c.a);
        GX_TexCoord2f32(uv ? uv[i][0] : 0, uv ? uv[i][1] : 0);
    }
    GX_End();
}

/* ---------------------------------------------------------------- cuadro */
void ta_commit_begin()
{
    tev_tex = -1;
    tev_obj = 0;
    GX_InvalidateTexAll();
    GX_SetViewport(0, 0, tf_rmode->fbWidth, tf_rmode->efbHeight, 0, 1);
}
void ta_commit_end() { }
void ta_render() { }

void video_display_on_vblank()
{
    /* linea de diagnostico del buzon (ver tf_main.c) */
    if (tf_diag_show) {
        char line[200];
        tf_diag_line(line, sizeof(line));
        tf_draw_debug_line(4, 456, rgb(120, 120, 120), line);
    }
    GX_DrawDone();
    xfb_cur ^= 1;
    GX_CopyDisp(xfb[xfb_cur], GX_TRUE);
    GX_Flush();
    VIDEO_SetNextFramebuffer(xfb[xfb_cur]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    tf_input_poll();
    tev_tex = -1;
    tev_obj = 0;
}

/* ---------------------------------------------------------------- texturas
 * Los formatos de 16 bits de GX (RGB565, RGB5A3, IA8) van en bloques de 4x4 pixeles de 32 bytes. */
static inline u32 tile_index(int x, int y, int w) { return ((y >> 2) * (w >> 2) + (x >> 2)) * 16 + (y & 3) * 4 + (x & 3); }

static u16 to_gx(u16 p, u32 mode)
{
    if (mode == TA_TEXTUREMODE_RGB565) return p;
    if (mode == TA_TEXTUREMODE_ARGB1555) return (p & 0x8000) ? p : 0x0000;      /* RGB5A3: 1RRRRRGGGGGBBBBB o transparente */
    if (mode == TA_TEXTUREMODE_ARGB4444) {
        u32 a = p >> 12, r = (p >> 8) & 15, g = (p >> 4) & 15, b = p & 15;
        if (a == 15) return 0x8000 | ((r << 1 | r >> 3) << 10) | ((g << 1 | g >> 3) << 5) | (b << 1 | b >> 3);
        return ((a >> 1) << 12) | (r << 8) | (g << 4) | b;
    }
    return p;
}

void tf_vram_init_obj(tf_vram_t *v)
{
    u8 fmt = v->mode == TA_TEXTUREMODE_RGB565 ? GX_TF_RGB565 : v->mode == TF_MODE_IA8 ? GX_TF_IA8 : GX_TF_RGB5A3;
    GX_InitTexObj(&v->obj, v->data, v->size, v->size, fmt, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GX_InitTexObjLOD(&v->obj, GX_LINEAR, GX_LINEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
    v->ready = 1;
}

void *ta_texture_malloc(int uvsize, int bitsize)
{
    (void)bitsize;
    tf_vram_t *v = calloc(1, sizeof(tf_vram_t));
    if (!v) return 0;
    v->size = uvsize;
    v->mode = TA_TEXTUREMODE_ARGB1555;
    v->data = memalign(32, uvsize * uvsize * 2);
    if (!v->data) { free(v); return 0; }
    memset(v->data, 0, uvsize * uvsize * 2);
    DCFlushRange(v->data, uvsize * uvsize * 2);
    return v;
}

void ta_texture_free(void *vram)
{
    tf_vram_t *v = vram;
    if (!v) return;
    free(v->data);
    free(v);
}

/* data: pixeles de 16 bits en filas, en el formato de la textura (el de su texture_description_t) */
int ta_texture_load(void *offset, int uvsize, int bitsize, void *data)
{
    (void)bitsize;
    tf_vram_t *v = offset;
    if (!v || !data) return -1;
    const u16 *src = data;
    u16 *dst = v->data;
    for (int y = 0; y < uvsize; y++)
        for (int x = 0; x < uvsize; x++) dst[tile_index(x, y, uvsize)] = to_gx(src[y * uvsize + x], v->mode);
    DCFlushRange(v->data, uvsize * uvsize * 2);
    GX_InvalidateTexAll();
    tf_vram_init_obj(v);
    return 0;
}

texture_description_t *ta_texture_desc_direct(void *offset, int uvsize, uint32_t mode)
{
    texture_description_t *d = calloc(1, sizeof(*d));
    if (!d) return 0;
    tf_vram_t *v = offset;
    v->mode = mode;
    tf_vram_init_obj(v);
    d->vram_location = offset; d->texture_mode = mode; d->uvsize = uvsize;
    d->width = d->height = uvsize;
    return d;
}

texture_description_t *ta_texture_desc_malloc_direct(int uvsize, void *data, uint32_t mode)
{
    void *v = ta_texture_malloc(uvsize, 16);
    if (!v) return 0;
    texture_description_t *d = ta_texture_desc_direct(v, uvsize, mode);
    if (!d) { ta_texture_free(v); return 0; }
    d->vram_owned = 1;
    ta_texture_load(v, uvsize, 16, data);
    return d;
}

void ta_texture_desc_free(texture_description_t *d)
{
    if (!d) return;
    if (d->vram_owned) ta_texture_free(d->vram_location);
    free(d);
}

/* ---------------------------------------------------------------- poligonos */
void ta_fill_box(uint32_t type, vertex_t *v, color_t color)
{
    (void)type;
    float xy[4][2];
    for (int i = 0; i < 4; i++) { xy[i][0] = v[i].x; xy[i][1] = v[i].y; }
    use_color();
    quad(xy, 0, color);
}

void ta_draw_quad(uint32_t type, textured_vertex_t *v, texture_description_t *t)
{
    (void)type;
    if (!t || !t->vram_location) return;
    float xy[4][2], uv[4][2];
    for (int i = 0; i < 4; i++) { xy[i][0] = v[i].x; xy[i][1] = v[i].y; uv[i][0] = v[i].u; uv[i][1] = v[i].v; }
    use_texture(&((tf_vram_t *)t->vram_location)->obj);
    quad(xy, uv, rgb(255, 255, 255));
}

void ta_draw_quad_uv(uint32_t type, vertex_t *v, uv_t *tc, texture_description_t *t)
{
    (void)type;
    if (!t || !t->vram_location) return;
    float xy[4][2], uv[4][2];
    for (int i = 0; i < 4; i++) { xy[i][0] = v[i].x; xy[i][1] = v[i].y; uv[i][0] = tc[i].u; uv[i][1] = tc[i].v; }
    use_texture(&((tf_vram_t *)t->vram_location)->obj);
    quad(xy, uv, rgb(255, 255, 255));
}

/* ---------------------------------------------------------------- letras (cache de font.c en hojas de 256x256 IA8)
 * Igual que ta-freetype.c de libnaomi, pero la intensidad del glifo va entera en el alfa (8 bits). */
#define SHEET 256
typedef struct { tf_vram_t *sheet; int u, v; } glyph_t;
static tf_vram_t **sheets;
static int nsheets;
static tf_vram_t *cur;
static int uloc, vloc, vsize = -1;

void __ta_font_cache_discard()
{
    for (int i = 0; i < nsheets; i++) ta_texture_free(sheets[i]);
    free(sheets);
    sheets = 0; nsheets = 0; cur = 0;
    uloc = vloc = 0; vsize = -1;
}
void __video_font_cache_discard() { }

static tf_vram_t *new_sheet(void)
{
    tf_vram_t *v = ta_texture_malloc(SHEET, 16);
    if (!v) return 0;
    v->mode = TF_MODE_IA8;
    tf_vram_init_obj(v);
    tf_vram_t **n = realloc(sheets, sizeof(*n) * (nsheets + 1));
    if (!n) { ta_texture_free(v); return 0; }
    sheets = n; sheets[nsheets++] = v;
    return v;
}

static font_cache_entry_t *cache_create(uint32_t index, int advancex, int advancey, int bitmap_left, int bitmap_top,
                                        int width, int height, int mode, uint8_t *buffer)
{
    font_cache_entry_t *e = malloc(sizeof(*e));
    glyph_t *g = malloc(sizeof(*g));
    if (!e || !g) { free(e); free(g); return 0; }
    e->index = index; e->cache_namespace = FONT_CACHE_TA;
    e->advancex = advancex; e->advancey = advancey;
    e->bitmap_left = bitmap_left; e->bitmap_top = bitmap_top;
    e->mode = mode; e->width = width; e->height = height;
    e->data = g;
    g->sheet = 0; g->u = g->v = 0;
    if (width > 0 && height > 0 && mode == FT_PIXEL_MODE_GRAY && width < SHEET && height < SHEET) {
        if (cur && uloc + width >= SHEET) { uloc = 0; vloc += vsize; vsize = -1; }
        if (!cur || vloc + height >= SHEET) {
            cur = new_sheet();
            uloc = vloc = 0; vsize = -1;
        }
        if (cur) {
            u8 *d = cur->data;
            for (int y = 0; y < height; y++)
                for (int x = 0; x < width; x++) {
                    u32 i = tile_index(uloc + x, vloc + y, SHEET) * 2;
                    d[i] = buffer[y * width + x];   /* A */
                    d[i + 1] = 0xFF;                /* I */
                }
            DCFlushRange(cur->data, SHEET * SHEET * 2);
            GX_InvalidateTexAll();
            g->sheet = cur; g->u = uloc; g->v = vloc;
            uloc += width;
            if (height > vsize) vsize = height;
        }
    }
    return e;
}

static void draw_cached(int x, int y, unsigned int width, unsigned int height, void *data, color_t color)
{
    glyph_t *g = data;
    if (!g->sheet) return;
    float u0 = (float)g->u / SHEET, v0 = (float)g->v / SHEET;
    float u1 = (float)(g->u + width) / SHEET, v1 = (float)(g->v + height) / SHEET;
    float xy[4][2] = { { x, y + height }, { x, y }, { x + width, y }, { x + width, y + height } };
    float uv[4][2] = { { u0, v1 }, { u0, v0 }, { u1, v0 }, { u1, v1 } };
    use_texture(&g->sheet->obj);
    quad(xy, uv, color);
}

static void draw_uncached(int x, int y, unsigned int w, unsigned int h, uint8_t *data, color_t c)
{
    (void)x; (void)y; (void)w; (void)h; (void)data; (void)c;
}

int ta_draw_character(int x, int y, font_t *fontface, color_t color, int ch)
{
    return _font_draw_calc_character(x, y, fontface, color, ch, 0, &cache_create, FONT_CACHE_TA, &draw_uncached, &draw_cached);
}

int ta_draw_text(int x, int y, font_t *fontface, color_t color, const char * const msg, ...)
{
    if (!msg) return -1;
    char buffer[2048];
    va_list args;
    va_start(args, msg);
    int length = vsnprintf(buffer, sizeof(buffer) - 1, msg, args);
    va_end(args);
    if (length <= 0) return 0;
    buffer[length < 2047 ? length : 2047] = 0;
    return _font_draw_calc_text(x, y, fontface, color, buffer, 0, &cache_create, FONT_CACHE_TA, &draw_uncached, &draw_cached);
}

/* ---------------------------------------------------------------- texto de depuracion de 8x8 (fuente de libnaomi) */
static tf_vram_t *dbg;   /* 128x128 IA8: 16x16 caracteres de 8x8 */
static void dbg_init(void)
{
    dbg = ta_texture_malloc(128, 16);
    if (!dbg) return;
    dbg->mode = TF_MODE_IA8;
    u8 *d = dbg->data;
    for (int ch = 0; ch < 256; ch++)
        for (int r = 0; r < 8; r++) {
            u8 bits = __font_data[ch * 8 + r];
            for (int c = 0; c < 8; c++) {
                int x = (ch & 15) * 8 + c, y = (ch >> 4) * 8 + r;
                u32 i = tile_index(x, y, 128) * 2;
                d[i] = (bits & (0x80 >> c)) ? 0xFF : 0x00;
                d[i + 1] = 0xFF;
            }
        }
    DCFlushRange(dbg->data, 128 * 128 * 2);
    tf_vram_init_obj(dbg);
    GX_InitTexObjLOD(&dbg->obj, GX_NEAR, GX_NEAR, 0, 0, 0, GX_FALSE, GX_FALSE, GX_ANISO_1);
}

void tf_draw_debug_line(int x, int y, color_t color, const char *text)
{
    if (!dbg) dbg_init();
    if (!dbg) return;
    use_texture(&dbg->obj);
    int tx = x, ty = y;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if (*p == '\n') { tx = x; ty += 8; continue; }
        if (tx + 8 > 640) { tx = x; ty += 8; }
        float u0 = (*p & 15) * 8 / 128.0f, v0 = (*p >> 4) * 8 / 128.0f, u1 = u0 + 8 / 128.0f, v1 = v0 + 8 / 128.0f;
        float xy[4][2] = { { tx, ty + 8 }, { tx, ty }, { tx + 8, ty }, { tx + 8, ty + 8 } };
        float uv[4][2] = { { u0, v1 }, { u0, v0 }, { u1, v0 }, { u1, v1 } };
        quad(xy, uv, color);
        tx += 8;
    }
}

void video_draw_debug_text(int x, int y, color_t color, const char * const msg, ...)
{
    char buffer[1024];
    va_list args;
    va_start(args, msg);
    vsnprintf(buffer, sizeof(buffer), msg, args);
    va_end(args);
    tf_draw_debug_line(x, y, color, buffer);
}
