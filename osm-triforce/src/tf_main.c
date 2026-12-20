/*
 * osm-triforce: arranque y plataforma del menu en la Triforce (libogc).
 *  - Claves del lector, lectura cifrada de la DIMM (DI 0xA8) y buzon de la NetDIMM: copiados del frontend de
 *    mame2003-triforce, probado en la placa (10-dic-2026).
 *  - Datos del menu (ajustes, lista de juegos, fuente de reserva, fotos): la Pi los pone al final de la imagen y
 *    escribe su posicion en tf_menu_slot (ver tools/menu_data.py). Todos los enteros en big-endian.
 *  - Mensajes con la Pi (protocolo de libnaomi, message.py en la Pi): en NAOMI la NetDIMM pasa a la placa los
 *    peek/poke de la Pi por los registros del cartucho; en la Triforce llegan al buzon con las ordenes de Sega
 *    (5 = leer 32 bits, 6 = escribir; formato de Mario Kart, ver mbox_handle()). Comprobado en la placa que llegan.
 */
#include <gccore.h>
#include <ogc/si.h>
#include <ogc/lwp_watchdog.h>
#include <ogc/lwp.h>
#include <ogc/mutex.h>
#include <ogc/irq.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <malloc.h>
#include <unistd.h>
#include "tf.h"
#include <zlib.h>

void menu_main(void);  /* main() de osm-fotos/netbootmenu/main.c, compilado con -Dmain=menu_main */

/* ---------------------------------------------------------------- claves y DIMM (de mame2003-triforce) */
#define KEY_A 0x4756534Au   /* bytes 0..11 de la cabecera de la imagen (GVSJ8P...) */
#define KEY_B 0x38500000u
#define KEY_C 0x01000000u
u32 tf_lowmem[8] __attribute__((aligned(32))) = { 0x5A5A5A5A, 0x5A5A5A5A, 0x5A5A5A5A, 0x5A5A5A5A, 0x5A5A5A5A, 0x5A5A5A5A, 0x5A5A5A5A, 0x5A5A5A5A };
static u32 key_a = KEY_A, key_b = KEY_B, key_c = KEY_C;
/* tf_entry (punto de entrada, -Wl,-e,tf_entry) copia 0x80000000..1F (claves que deja SegaBoot) antes de que libogc
 * lo borre; en la placa se entra en modo real (MSR[DR]=0). */
__asm__(".section .text\n"
        ".globl tf_entry\n"
        "tf_entry:\n"
        "  lis 3,0x8000\n"
        "  lis 7,tf_lowmem@ha\n"
        "  addi 7,7,tf_lowmem@l\n"
        "  mfmsr 9\n"
        "  andi. 9,9,0x10\n"
        "  bne 2f\n"
        "  clrlwi 3,3,2\n"
        "  clrlwi 7,7,2\n"
        "2:\n"
        "  mr 10,7\n"
        "  li 8,8\n"
        "  mtctr 8\n"
        "1:\n"
        "  lwz 4,0(3)\n"
        "  stw 4,0(7)\n"
        "  addi 3,3,4\n"
        "  addi 7,7,4\n"
        "  bdnz 1b\n"
        "  dcbf 0,10\n"
        "  sync\n"
        "  b __app_start\n"
        ".previous\n");

#define DI ((volatile u32 *)0xCC006000)
#define PI_RESET ((volatile u32 *)0xCC003024)
static u8 bounce[0x10000] __attribute__((aligned(32)));
static u32 di_last_sr;
static u32 di_tmo = 50000000u;

static bool di_cmd(u32 op, u32 w1, u32 w2, void *buf, u32 len, int dir)
{
    if (dir) DCFlushRange(buf, len); else DCInvalidateRange(buf, len);
    DI[0] = 0x54;
    DI[2] = ((1u << 16) | op) ^ key_a;
    DI[3] = w1 ^ key_b;
    DI[4] = w2 ^ key_c;
    DI[5] = (u32)buf & 0x1FFFFFFF;
    DI[6] = len;
    __asm__ volatile("sync" ::: "memory");
    DI[7] = 3 | (dir ? 4 : 0);
    __asm__ volatile("sync" ::: "memory");
    for (u32 n = 0; n < di_tmo; n++)
        if (!(DI[7] & 1)) {
            di_last_sr = DI[0];
            if (!dir) DCInvalidateRange(buf, len);
            return !(di_last_sr & 0x04);
        }
    di_last_sr = 0xFFFFFFFF;
    return false;
}

static bool di_imm(u32 op, u32 w1, u32 w2)
{
    DI[0] = 0x54;
    DI[2] = ((1u << 16) | op) ^ key_a;
    DI[3] = w1 ^ key_b;
    DI[4] = w2 ^ key_c;
    __asm__ volatile("sync" ::: "memory");
    DI[7] = 1;
    __asm__ volatile("sync" ::: "memory");
    for (u32 n = 0; n < di_tmo; n++)
        if (!(DI[7] & 1)) { di_last_sr = DI[0]; return !(di_last_sr & 0x04); }
    di_last_sr = 0xFFFFFFFF;
    return false;
}

static bool di_read(u32 offset, u32 len, void *dst) { return di_cmd(0xA8, offset >> 2, len, dst, len, 0); }
static bool di_write(u32 offset, u32 len, const void *src) { return di_cmd(0xAA, offset >> 2, len, (void *)src, len, 1); }

static void di_reset(void)
{
    u32 v = *PI_RESET;
    *PI_RESET = (v & ~4u) | 1u;
    udelay(12);
    *PI_RESET = v | 5u;
    udelay(200000);
}

/* la imagen empieza por las claves de su cabecera: si se leen bien, las claves del lector son las buenas */
static int dimm_try(void)
{
    memset(bounce, 0, 32);
    if (!di_read(0, 32, bounce)) return 0;
    return ((u32 *)bounce)[0] == KEY_A;
}

static char dimm_msg[96];
static bool dimm_sync(void)
{
    static u8 inq[32] __attribute__((aligned(32)));
    int ok = 0;
    char *m = dimm_msg; m[0] = 0;
    if (tf_lowmem[0] != 0x5A5A5A5A && (tf_lowmem[0] | tf_lowmem[1] | tf_lowmem[2])) {
        key_a = tf_lowmem[0]; key_b = tf_lowmem[1]; key_c = tf_lowmem[2];
        ok = dimm_try(); strcat(m, ok ? "1 OK " : "1 no ");
    } else strcat(m, "1 - ");
    if (!ok) {
        key_a = KEY_A; key_b = KEY_B; key_c = KEY_C;
        di_reset();
        di_cmd(0x12, 0, 32, inq, 32, 0);
        di_cmd(0x12, 0, 32, inq, 32, 0);
        ok = dimm_try(); strcat(m, ok ? "2 OK " : "2 no ");
    }
    if (!ok) { di_reset(); ok = dimm_try(); strcat(m, ok ? "3 OK " : "3 no "); }
    if (!ok) { key_a = key_b = key_c = 0; di_reset(); ok = dimm_try(); strcat(m, ok ? "4 OK " : "4 no "); }
    sprintf(m + strlen(m), "DISR %08x", (unsigned)di_last_sr);
    return ok;
}

static mutex_t di_mutex = LWP_MUTEX_NULL;
void tf_di_lock(void) { if (di_mutex != LWP_MUTEX_NULL) LWP_MutexLock(di_mutex); }
void tf_di_unlock(void) { if (di_mutex != LWP_MUTEX_NULL) LWP_MutexUnlock(di_mutex); }

/* lectura de cualquier trozo de la imagen (cart_read de libnaomi) */
static int dimm_ok = 0;
void cart_read(void *dst, uint32_t src, unsigned int len)
{
    u8 *out = dst;
    if (!dimm_ok) { memset(dst, 0, len); return; }
    tf_di_lock();
    while (len) {
        u32 base = src & ~31u, skip = src - base;
        u32 n = (skip + len + 31) & ~31u;
        if (n > sizeof(bounce)) n = sizeof(bounce);
        u32 take = n - skip; if (take > len) take = len;
        if (!di_read(base, n, bounce)) memset(bounce, 0, n);
        memcpy(out, bounce + skip, take);
        out += take; src += take; len -= take;
    }
    tf_di_unlock();
}

/* ---------------------------------------------------------------- datos del menu
 * La Pi busca "OSMTRIF1" en la imagen y escribe detras (big-endian) donde ha puesto el bloque de ajustes
 * (el mismo que en NAOMI va en 0x0D000000: config_t + lista de juegos + fuente de reserva) y su tamano. */
volatile u32 tf_menu_slot[8] __attribute__((aligned(32), used)) = { 0x4F534D54, 0x52494631, 0, 0, 0, 0, 0, 0 };
uint8_t *tf_config_ram;
static u32 cfg_off, cfg_len;

static void load_config(void)
{
    cfg_off = tf_menu_slot[2]; cfg_len = tf_menu_slot[3];
    if (dimm_ok && cfg_off && cfg_len && cfg_len < 16 * 1024 * 1024) {
        tf_config_ram = memalign(32, (cfg_len + 31) & ~31u);
        if (tf_config_ram) { cart_read(tf_config_ram, cfg_off, cfg_len); return; }
    }
    /* sin datos (imagen sin preparar por la Pi): ajustes vacios, el menu dice que no hay juegos */
    static u32 empty[64] __attribute__((aligned(32)));
    memset(empty, 0, sizeof(empty));
    empty[0] = sizeof(empty);   /* game_list_offset */
    tf_config_ram = (uint8_t *)empty;
}

/* ---------------------------------------------------------------- integridad de la imagen
 * La memoria de la NetDIMM conserva la imagen al apagar, pero con bits cambiados, y la Triforce la arranca sola al
 * encender (el menu va sin CRC de la NetDIMM: con CRC, la NetDIMM no acepta otro juego mientras el menu corre;
 * 2026-12-21). La Pi deja en tf_menu_slot[4..6] el tamano, el CRC32 de la imagen (con esos 8 bytes a cero) y la
 * posicion de tf_menu_slot en la imagen; el menu lo comprueba al arrancar y lo dice en su aviso de vida.
 *   tf_integrity: -1 sin mirar, 0 bien, 1 estropeada, 2 imagen sin suma */
volatile int tf_integrity = -1;
static char integ_msg[96];
static void check_integrity(void)
{
    u32 len = tf_menu_slot[4], want = tf_menu_slot[5], pos = tf_menu_slot[6];
    if (!dimm_ok || !len) { tf_integrity = 2; return; }
    if (len > (64u << 20) || (len & 31) || pos + 24 > len) { tf_integrity = 1; return; }
    static u8 buf[0x10000] __attribute__((aligned(32)));
    uLong c = crc32(0L, Z_NULL, 0);
    for (u32 off = 0; off < len; ) {
        u32 n = len - off;
        if (n > sizeof(buf)) n = sizeof(buf);
        cart_read(buf, off, n);
        for (u32 k = pos + 16; k < pos + 24; k++)
            if (k >= off && k < off + n) buf[k - off] = 0;
        c = crc32(c, buf, n);
        off += n;
    }

    tf_integrity = ((u32)c == want) ? 0 : 1;
    snprintf(integ_msg, sizeof(integ_msg), "suma %08x esperada %08x  tamano %u  marca %u",
             (unsigned)c, (unsigned)want, (unsigned)len, (unsigned)pos);
}

/* ---------------------------------------------------------------- avisos a la Pi por la DIMM
 * En la placa la NetDIMM no recoge las respuestas del buzon (2026-12-20: la respuesta se queda escrita en +0x20 y
 * la Pi espera 15-28 s por cada peek), asi que el menu no le contesta: deja la eleccion y los ajustes en la DIMM,
 * 4 KB por debajo del buzon (fuera de la imagen), y la Pi los lee con netdimm receive_chunk. Comprobado en la placa
 * que el menu escribe ahi (vacia la casilla del buzon) y que la Pi lo lee.
 * Dos registros de 0x80 bytes, big-endian: +0x00 ajustes, +0x80 eleccion.
 *   0 "TFM1", 4 numero que pone la Pi en los ajustes (+60) en cada envio, 8 contador, 12 tipo (1 eleccion,
 *   2 ajustes, 3 aviso de vida al arrancar), 16 juego, 20..83 los 64 bytes de ajustes. */
static int bz_st; static u32 bz_base; static volatile u32 host_posts;
#define HOST_REC_MAGIC 0x54464D31u
int tf_host_post(u32 kind, u32 index, const void *cfg64)
{
    static u32 seq;
    static u8 rec[0x80] __attribute__((aligned(32)));
    if (bz_st != 1 || bz_base < 0x2000) return -1;
    memset(rec, 0, sizeof(rec));
    u32 *w = (u32 *)rec;
    w[0] = HOST_REC_MAGIC;
    w[1] = (tf_config_ram && cfg_len >= 64) ? *(u32 *)(tf_config_ram + 60) : 0;
    w[2] = ++seq;
    w[3] = kind;
    w[4] = index;
    if (cfg64) memcpy(rec + 20, cfg64, 64);
    u32 addr = bz_base - 0x1000 + (kind == 1 ? 0x80 : 0);
    tf_di_lock();
    bool ok = di_write(addr, sizeof(rec), rec);
    tf_di_unlock();
    host_posts++;
    return ok ? 0 : -2;
}

/* Tras elegir juego (message.c, "Pi local") el menu espera a que la Pi lo mande. En la placa no llega la orden 7 de
 * reinicio del buzon (2026-12-20), asi que la Pi, al terminar de mandar el juego, escribe "TFGO" + su numero en
 * +0x100 de la misma zona y el menu se reinicia (SegaBoot carga el juego nuevo). */
volatile int tf_host_waiting;
/* Mientras WiPi manda el juego, su netdimm.py (con pi/patch_netdimm_progress.py) escribe "TFPR" + numero + % en
 * +0x110, por la misma conexion del envio. -1 = todavia nada. message.c lo pasa a la barra de carga del menu. */
volatile int tf_host_pct = -1;
static int host_go_seen(void)
{
    static u8 b[32] __attribute__((aligned(32)));
    if (bz_st != 1 || bz_base < 0x2000) return 0;
    memset(b, 0, 32);
    if (!di_read(bz_base - 0x1000 + 0x100, 32, b)) return 0;
    u32 *w = (u32 *)b;
    u32 nonce = (tf_config_ram && cfg_len >= 64) ? *(u32 *)(tf_config_ram + 60) : 0;
    if (w[4] == 0x54465052u && w[5] == nonce && w[6] <= 100) tf_host_pct = (int)w[6];
    return w[0] == 0x5446474Fu && w[1] == nonce;
}

/* ---------------------------------------------------------------- JVS (de mame2003-triforce, probado en placa) */
static u32 si_out[32] __attribute__((aligned(32)));
static u32 si_in[32] __attribute__((aligned(32)));
static volatile int si_done;
static int si_busy;
static u64 si_t0;
static void si_cb(s32 chan, u32 type) { (void)chan; (void)type; si_done = 1; }

static int jvs_start(const u8 *frame, u8 len)
{
    u8 *o = (u8 *)si_out;
    memset(si_out, 0, sizeof(si_out));
    memset(si_in, 0, sizeof(si_in));
    o[0] = 0x70; o[1] = 2 + len; o[2] = 0x40; o[3] = len;
    memcpy(o + 4, frame, len);
    { u8 sum = 0; for (int i = 0; i < 127; i++) sum += o[i]; o[127] = (u8)~sum; }   /* la placa base la exige */
    DCFlushRange(si_out, sizeof(si_out));
    si_done = 0;
    if (!SI_Transfer(SI_CHAN0, si_out, 128, si_in, 128, si_cb, 0)) return 0;
    si_busy = 1; si_t0 = gettime();
    return 1;
}

static int jvs_check(void)
{
    if (!si_busy) return -1;
    if (si_done) { si_busy = 0; return 1; }
    if (ticks_to_millisecs(gettime() - si_t0) > 300) { si_busy = 0; return -1; }
    return 0;
}

static int jvs_transfer(const u8 *frame, u8 len)
{
    if (si_busy) { while (!jvs_check()) ; }
    if (!jvs_start(frame, len)) return 0;
    int r; while (!(r = jvs_check())) ;
    return r > 0;
}

static int jvs_unescape(const u8 *s, int n, u8 *d, int cap)
{
    int w = 0;
    for (int i = 0; i < n; i++) {
        u8 v = s[i];
        if (v == 0xD0) { if (++i >= n) return -1; v = s[i] + 1; }
        if (w >= cap) return -1;
        d[w++] = v;
    }
    return w;
}

static u8 jvs_sys, jvs_p1[2], jvs_p2[2];
static u16 jvs_an[4] = { 0x8000, 0x8000, 0x8000, 0x8000 };
static int jvs_ok;

static void jvs_init(void)
{
    static const u8 reset[] = {0xE0, 0xFF, 0x03, 0xF0, 0xD9, 0xCB};
    static const u8 addr[] = {0xE0, 0xFF, 0x03, 0xF1, 0x01, 0xF4};
    jvs_transfer(reset, sizeof(reset));
    jvs_transfer(reset, sizeof(reset));
    jvs_transfer(addr, sizeof(addr));
}

static void jvs_parse(void)
{
    jvs_ok = 0;
    const u8 *r = (const u8 *)si_in;
    if (r[0] != 0x01 || r[2] != 0x40 || r[4] != 0xE0) return;
    u8 d[48];
    int n = jvs_unescape(r + 5, r[3] - 1, d, sizeof(d));
    if (n < 9 || d[0] != 0x00 || d[2] != 0x01 || d[3] != 0x01) return;
    jvs_sys = d[4]; jvs_p1[0] = d[5]; jvs_p1[1] = d[6]; jvs_p2[0] = d[7]; jvs_p2[1] = d[8];
    jvs_ok = 1;
    if (n >= 18 && d[9] == 0x01)
        for (int i = 0; i < 4; i++) jvs_an[i] = (d[10 + 2 * i] << 8) | d[11 + 2 * i];
}

static void jvs_poll(void)
{
    static int fails;
    static const u8 f[9] = {0xE0, 0x01, 0x06, 0x20, 0x02, 0x02, 0x22, 0x04, 0x01 + 0x06 + 0x20 + 0x02 + 0x02 + 0x22 + 0x04};
    int r = jvs_check();
    if (r == 0) return;
    if (r > 0) jvs_parse(); else jvs_ok = 0;
    if (!jvs_ok && ++fails >= 120) { fails = 0; jvs_init(); }
    jvs_start(f, 9);
}

/* ---------------------------------------------------------------- mandos con la forma de libnaomi */
static jvs_buttons_t b_raw, b_now, b_prev;

static void jvs_player(player_buttons_t *p, const u8 *sw)
{
    /* mismos bits que libnaomi (maple.c): el menu se maneja igual que en NAOMI con la misma placa de E/S */
    p->start = (sw[0] >> 7) & 1; p->service = (sw[0] >> 6) & 1;
    p->up = (sw[0] >> 5) & 1; p->down = (sw[0] >> 4) & 1;
    p->left = (sw[0] >> 3) & 1; p->right = (sw[0] >> 2) & 1;
    p->button1 = (sw[0] >> 1) & 1; p->button2 = sw[0] & 1;
    p->button3 = (sw[1] >> 7) & 1; p->button4 = (sw[1] >> 6) & 1;
    p->button5 = (sw[1] >> 5) & 1; p->button6 = (sw[1] >> 4) & 1;
}

void tf_input_poll(void)
{
    jvs_poll();
    PAD_ScanPads();
    jvs_buttons_t b;
    memset(&b, 0, sizeof(b));
    if (jvs_ok) {
        b.test = (jvs_sys >> 7) & 1;
        jvs_player(&b.player1, jvs_p1);
        jvs_player(&b.player2, jvs_p2);
    }
    b.player1.analog1 = jvs_an[0] >> 8; b.player1.analog2 = jvs_an[1] >> 8;
    b.player1.analog3 = jvs_an[2] >> 8; b.player1.analog4 = jvs_an[3] >> 8;
    b.player2.analog1 = b.player2.analog2 = b.player2.analog3 = b.player2.analog4 = 0x80;
    /* mando de GameCube (puertos 2-4: en Dolphin el 1 es la placa base): para probar sin mueble */
    for (int i = 1; i < 4; i++) {
        u32 h = PAD_ButtonsHeld(i);
        s8 sx = PAD_StickX(i), sy = PAD_StickY(i);
        player_buttons_t *p = &b.player1;
        p->up |= (h & PAD_BUTTON_UP) || sy > 50;
        p->down |= (h & PAD_BUTTON_DOWN) || sy < -50;
        p->left |= (h & PAD_BUTTON_LEFT) || sx < -50;
        p->right |= (h & PAD_BUTTON_RIGHT) || sx > 50;
        p->start |= !!(h & PAD_BUTTON_START);
        p->button1 |= !!(h & PAD_BUTTON_A);
        p->button2 |= !!(h & PAD_BUTTON_B);
        p->button3 |= !!(h & PAD_BUTTON_X);
        p->button4 |= !!(h & PAD_BUTTON_Y);
        p->service |= !!(h & PAD_TRIGGER_L);
        b.test |= !!(h & PAD_TRIGGER_Z);
    }
    b_raw = b;
}

/* como en libnaomi: "pulsado" y "soltado" son respecto a la llamada anterior */
void maple_poll_buttons() { b_prev = b_now; b_now = b_raw; }
jvs_buttons_t maple_buttons_held() { return b_now; }

static jvs_buttons_t edge(int pressed)
{
    jvs_buttons_t r;
    const u8 *a = (const u8 *)&b_now, *o = (const u8 *)&b_prev;
    u8 *d = (u8 *)&r;
    for (unsigned i = 0; i < sizeof(r); i++) d[i] = pressed ? (a[i] && !o[i]) : (!a[i] && o[i]);
    /* los analogicos van tal cual */
    r.player1.analog1 = b_now.player1.analog1; r.player1.analog2 = b_now.player1.analog2;
    r.player1.analog3 = b_now.player1.analog3; r.player1.analog4 = b_now.player1.analog4;
    r.player2.analog1 = b_now.player2.analog1; r.player2.analog2 = b_now.player2.analog2;
    r.player2.analog3 = b_now.player2.analog3; r.player2.analog4 = b_now.player2.analog4;
    return r;
}
jvs_buttons_t maple_buttons_pressed() { return edge(1); }
jvs_buttons_t maple_buttons_released() { return edge(0); }

/* ---------------------------------------------------------------- tiempos, reloj, EEPROM, sistema */
#define NTIMERS 16
static u64 timer_end[NTIMERS];
static u8 timer_used[NTIMERS];
int timer_start(uint32_t us)
{
    for (int i = 0; i < NTIMERS; i++)
        if (!timer_used[i]) { timer_used[i] = 1; timer_end[i] = gettime() + microsecs_to_ticks(us); return i; }
    return -1;
}
void timer_stop(int t) { if (t >= 0 && t < NTIMERS) timer_used[t] = 0; }
uint32_t timer_left(int t)
{
    if (t < 0 || t >= NTIMERS || !timer_used[t]) return 0;
    u64 now = gettime();
    return now >= timer_end[t] ? 0 : (u32)ticks_to_microsecs(timer_end[t] - now);
}
#define NPROF 8
static u64 prof_t0[NPROF];
static u8 prof_used[NPROF];
int profile_start()
{
    for (int i = 0; i < NPROF; i++) if (!prof_used[i]) { prof_used[i] = 1; prof_t0[i] = gettime(); return i; }
    return -1;
}
uint64_t profile_end(int p)
{
    if (p < 0 || p >= NPROF) return 0;
    prof_used[p] = 0;
    return ticks_to_microsecs(gettime() - prof_t0[p]);
}
uint32_t rtc_get() { u64 t = gettime(); return (u32)t ^ (u32)(t >> 32); }

int eeprom_read(eeprom_t *e)
{
    memset(e, 0, sizeof(*e));
    e->system.players = 2;    /* sin EEPROM: 2 jugadores (el menu lo cambia con force_players) */
    return 0;
}
int eeprom_write(eeprom_t *e) { (void)e; return 0; }
void enter_test_mode() { }    /* la Triforce no tiene el modo de test de la BIOS de NAOMI */

uint32_t irq_disable() { return IRQ_Disable(); }
void irq_restore(uint32_t l) { IRQ_Restore(l); }

static void fatal_screen(const char *title, const char *text);
void _irq_display_invariant(char *msg, char *failure, ...)
{
    char buf[256];
    va_list ap; va_start(ap, failure); vsnprintf(buf, sizeof(buf), failure, ap); va_end(ap);
    fatal_screen(msg, buf);
}

/* ---------------------------------------------------------------- reinicio */
void tf_reboot(const char *why)
{
    (void)why;
    /* SYS_HOTRESET: es lo que usa el MAME en la version probada en placa (10-dic-2026). Alternativa de Mario Kart
     * (PI 0xCC003024 = 7 y luego 4, sin tocar el lector) en NOTAS de triforce-crazytaxi: sin probar. */
    VIDEO_SetBlack(TRUE); VIDEO_Flush(); VIDEO_WaitVSync();
    SYS_ResetSystem(SYS_HOTRESET, 0, 0);
    for (;;) ;
}

/* ---------------------------------------------------------------- buzon de la NetDIMM */
static peek_call_t peek_hook;
static poke_call_t poke_hook;
void dimm_comms_attach_hooks(peek_call_t p, poke_call_t k) { peek_hook = p; poke_hook = k; }
void dimm_comms_detach_hooks() { peek_hook = 0; poke_hook = 0; }

static u8 bz_buf[32] __attribute__((aligned(32)));
static u8 bz_rsp[32] __attribute__((aligned(32)));
/* bz_st (0 preparando, 1 sondeando, <0 desactivado) y bz_base estan declarados arriba (tf_host_post) */
static u32 bz_param, bz_try;
static volatile u32 bz_polls, bz_reqs, bz_peeks, bz_pokes, bz_other;
static u8 bz_last[16];            /* ultima peticion que no fue peek/poke (diagnostico) */
static u8 bz_lastpp[16];          /* ultimo peek/poke */

static u32 le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static void put_le32(u8 *p, u32 v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static bool bz_exec(void) { return di_imm((bz_param << 8) | 0xAB, 0, 4); }

/* Peticion en el buzon (32 bytes): 0-1 se devuelven tal cual, 2 = numero de orden, 3 = grupo (0x80 = respuesta),
 * 4.. = datos, todo LE. Formato sacado de los manejadores de Sega del grupo 0 en Mario Kart Arcade GP (tabla de
 * 12 en 0x80363898) y comprobado en la placa (2026-12-20: la Pi leia 0xC0DE40 con la orden 5):
 *   4 = fijar base (datos+0)              respuesta: +4 estado
 *   5 = leer 32 bits en base + datos+0    respuesta: +4 estado, +8 valor
 *   6 = escribir datos+4 en base + datos+0  respuesta: +4 estado
 *   el resto (2, 3, 7...), la cabecera sola, como el MAME (sin contestar la 2 no llega la 7 de reinicio).
 * La Pi (netdimm.py) siempre usa 32 bits y no mira el estado; peek_memory/poke_memory miran los 24 bits bajos. */
static u32 bz_vbase;
static void mbox_handle(void)
{
    u8 id = bz_buf[2], fl = bz_buf[3];
    memset(bz_rsp, 0, 32);
    bz_rsp[0] = bz_buf[0]; bz_rsp[1] = bz_buf[1]; bz_rsp[2] = id; bz_rsp[3] = fl | 0x80;
    int reboot = 0;
    u32 off = le32(bz_buf + 4);
    if (fl & 0x7F) {
        memcpy(bz_last, bz_buf, 16);
        bz_other++;
    } else if (id == 4) {
        bz_vbase = off;
        put_le32(bz_rsp + 4, 1);
    } else if (id == 5 || id == 6) {
        u32 addr = bz_vbase + off;
        memcpy(bz_lastpp, bz_buf, 16);
        u32 l = irq_disable();
        if (id == 5) {
            put_le32(bz_rsp + 8, (addr & 3) ? 0 : (peek_hook ? peek_hook(addr, 4) : 0xFFFFFFFF));
            bz_peeks++;
        } else {
            if (!(addr & 3) && poke_hook) poke_hook(addr, 4, le32(bz_buf + 8));
            bz_pokes++;
        }
        irq_restore(l);
        put_le32(bz_rsp + 4, 1);
    } else {
        memcpy(bz_last, bz_buf, 16);
        bz_other++;
        /* 2 y 3: Mario Kart no contesta, pero el MAME si (cabecera sola) y es el que se reinicia al recibir un juego.
         * En la placa, sin contestar la 2 nunca llega la 7 (2026-12-20). */
        /* orden 7: la Pi va a enviar un juego. Como el MAME (probado): contestar y reiniciar */
        if (id == 7) reboot = 1;
    }
    {
        for (int t = 0; t < 3; t++) {     /* casilla de respuestas libre (en la placa la NetDIMM no la vacia: pocos intentos) */
            bz_exec();
            memset(bz_buf, 0, 32);
            if (!di_read(bz_base + 0x20, 32, bz_buf) || !(bz_buf[2] | bz_buf[3])) break;
        }
        bz_exec();
        di_write(bz_base + 0x20, 32, bz_rsp);
        bz_exec();
    }
    if (reboot) tf_reboot("orden 7");
}

static void mbox_poll(void)
{
    if (bz_st < 0) return;
    u32 old = di_tmo;
    di_tmo = 3000000u;
    bool ok = true;
    if (bz_st == 0) {
        memset(bz_buf, 0, 32);
        if (!(ok = di_read(0x80000000u, 32, bz_buf))) goto fin;
        bz_param = ((bz_buf[0] | bz_buf[1] << 8) & 0x100) ? 0 : 1;
        memset(bz_buf, 0, 32);
        if (!(ok = di_read(0x80000040u, 32, bz_buf))) goto fin;
        if (!memcmp(bz_buf + 4, "GCAM", 4)) {
            bz_base = le32(bz_buf) - 0x700000u;
            bz_st = 1;
        } else {
            memset(bz_buf, 0, 32); bz_buf[0] = 1;
            ok = di_write(0x80000040u, 32, bz_buf);
            if (++bz_try > 20) bz_st = -2;
        }
        goto fin;
    }
    if (!(ok = bz_exec())) goto fin;
    memset(bz_buf, 0, 32);
    if (!(ok = di_read(bz_base, 32, bz_buf))) goto fin;
    bz_polls++;
    if ((bz_buf[2] | bz_buf[3]) && !(bz_buf[3] & 0x80)) {
        bz_reqs++;
        mbox_handle();
        /* Como Sega (Mario Kart 0x802506f0): tras atender la peticion, 32 ceros en su casilla. Sin esto la
         * siguiente peticion igual (la Pi lee varias veces el mismo registro) no se distingue de la vieja. */
        static u8 zero[32] __attribute__((aligned(32)));
        memset(zero, 0, 32);
        bz_exec();
        di_write(bz_base, 32, zero);
        bz_exec();
    }
fin:
    di_tmo = old;
    if (!ok) bz_st = -1;
}

/* la Pi manda otro juego sin avisar (p. ej. desde la web): la cabecera de la imagen cambia o deja de leerse */
static void dimm_watch(void)
{
    static u8 base[32];
    static int have, errrow, chrow;
    static u8 buf[32] __attribute__((aligned(32)));
    memset(buf, 0, 32);
    if (!di_read(0, 32, buf)) errrow++;
    else {
        errrow = 0;
        if (!have) { memcpy(base, buf, 32); have = 1; }
        else chrow = memcmp(base, buf, 32) ? chrow + 1 : 0;
    }
    if (errrow >= 3 || chrow >= 2) tf_reboot("la DIMM ha cambiado");
}

static volatile int rst_flag;
static void rst_cb(u32 irq, void *ctx) { (void)irq; (void)ctx; rst_flag = 1; }

#define MBOX_PERIOD_US 4000
static lwp_t mbox_th;
static u8 mbox_stack[16384] __attribute__((aligned(32)));
static void *mbox_thread(void *arg)
{
    (void)arg;
    int n = 0;
    for (;;) {
        if (rst_flag) tf_reboot("boton de reset");
        tf_di_lock();
        mbox_poll();
        if (++n >= 500000 / MBOX_PERIOD_US) { n = 0; dimm_watch(); }
        static int g;
        if (tf_host_waiting && ++g >= 250000 / MBOX_PERIOD_US) {
            g = 0;
            if (host_go_seen()) { tf_di_unlock(); tf_reboot("la Pi ha mandado el juego"); }
        }
        tf_di_unlock();
        /* Aviso de vida (tipo 3, en +0x00) en cuanto la zona de la DIMM esta lista y la imagen comprobada: juego =
         * tf_integrity, y en los ajustes un numero de este arranque (la Pi lo distingue del aviso del arranque
         * anterior, que sigue en la DIMM con el mismo numero de envio). */
        static int hello_sent;
        if (!hello_sent && bz_st == 1 && tf_integrity >= 0) hello_sent = tf_host_post(3, (u32)tf_integrity, 0) == 0;
        /* Latido (+0x180, "TFHB" + numero + contador + tf_integrity) cada segundo: al encender, la Pi da el menu
         * por vivo cuando ve cambiar el contador (lo que quedo del arranque anterior no cambia) y lee el estado. */
        static u64 hb_t;
        static u32 hb_n;
        if (bz_st == 1 && bz_base >= 0x2000 && tf_integrity >= 0 && ticks_to_millisecs(gettime() - hb_t) >= 1000) {
            static u32 hb[8] __attribute__((aligned(32)));
            hb_t = gettime();
            hb[0] = 0x54464842;   /* TFHB */
            hb[1] = (tf_config_ram && cfg_len >= 64) ? *(u32 *)(tf_config_ram + 60) : 0;
            hb[2] = ++hb_n;
            hb[3] = (u32)tf_integrity;
            tf_di_lock();
            di_write(bz_base - 0x1000 + 0x180, sizeof(hb), hb);
            tf_di_unlock();
        }
        usleep(MBOX_PERIOD_US);
    }
    return 0;
}

/* ---------------------------------------------------------------- diagnostico */
int tf_diag_show = 1;   /* de momento siempre: hay que ver en la placa que llega al buzon */
void tf_diag_line(char *out, int cap)
{
    snprintf(out, cap,
             "DIMM %s  buzon %d  sondeos %u  avisos %u  peek %u poke %u otros %u  ult %02x%02x%02x%02x %02x%02x%02x%02x",
             dimm_ok ? "ok" : "NO", bz_st, (unsigned)bz_polls, (unsigned)host_posts, (unsigned)bz_peeks,
             (unsigned)bz_pokes, (unsigned)bz_other,
             bz_last[0], bz_last[1], bz_last[2], bz_last[3], bz_last[4], bz_last[5], bz_last[6], bz_last[7]);
}

/* ---------------------------------------------------------------- pantalla de error */
static void fatal_screen(const char *title, const char *text)
{
    for (;;) {
        ta_commit_begin();
        tf_draw_debug_line(40, 200, rgb(255, 80, 80), title);
        tf_draw_debug_line(40, 220, rgb(255, 255, 255), text);
        tf_draw_debug_line(40, 240, rgb(200, 200, 200), dimm_msg);
        ta_commit_end();
        ta_render();
        video_display_on_vblank();
    }
}

/* ---------------------------------------------------------------- arranque */
int main(void)
{
    tf_gx_init();             /* video 640x480 progresivo (monitor de 31 kHz) y GX */
    PAD_Init();
    SYS_SetResetCallback(rst_cb);
    SI_DisablePolling(0x80000000);   /* canal 0 = placa base: sin sondeo de mando */
    jvs_init();
    dimm_ok = dimm_sync();
    LWP_MutexInit(&di_mutex, false);
    load_config();
    check_integrity();        /* antes del hilo del buzon: lee la DIMM sin cerrojo */
    if (dimm_ok) {
        tf_di_lock();
        dimm_watch();             /* cabecera de referencia */
        tf_di_unlock();
        LWP_CreateThread(&mbox_th, mbox_thread, NULL, mbox_stack, sizeof(mbox_stack), 80);
    }
    if (tf_integrity == 1) {
        /* Imagen estropeada: no se dibuja nada con ella. La Pi lo ve en el aviso, manda otra y escribe TFGO. */
        tf_host_waiting = 1;
        fatal_screen("Imagen del menu danada: esperando a que la Pi mande otra", integ_msg);
    }
    tf_audio_init();
    menu_main();
    return 0;
}
