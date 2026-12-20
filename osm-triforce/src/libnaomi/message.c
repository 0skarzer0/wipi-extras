#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef FEATURE_ZLIB
#include <zlib.h>
#endif
#include "naomi/interrupt.h"
#include "naomi/message/message.h"
#include "naomi/message/packet.h"

/* osm-triforce: la Triforce es big-endian y la Pi (message.py) escribe las cabeceras en little-endian. */
static void le16_put(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }
static uint16_t le16_get(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t le32_get(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

#ifdef FEATURE_ZLIB
int zlib_decompress(uint8_t *compressed, unsigned int compressedlen, uint8_t *decompressed, unsigned int decompressedlen)
{
    int ret;
    z_stream strm;

    /* allocate inflate state */
    strm.zalloc = Z_NULL;
    strm.zfree = Z_NULL;
    strm.opaque = Z_NULL;
    strm.avail_in = compressedlen;
    strm.next_in = compressed;
    strm.avail_out = decompressedlen;
    strm.next_out = decompressed;
    ret = inflateInit(&strm);
    if (ret != Z_OK)
    {
        return -1;
    }

    ret = inflate(&strm, Z_NO_FLUSH);
    (void)inflateEnd(&strm);
    return ret == Z_STREAM_END ? 0 : -2;
}
#endif


/* ---------------------------------------------------------------- osm-triforce: "Pi local"
 * En la placa la NetDIMM no recoge las respuestas del buzon, asi que la Pi no puede contestar al menu. El menu se
 * contesta a si mismo lo que la Pi contestaria (lo mismo que hacia pi/triforce_menu.py) y deja la eleccion y los
 * ajustes en la DIMM (tf_host_post), donde la Pi los lee. Ids de osm-fotos/netbootmenu/common.h. */
#include <gctypes.h>
#include <ogc/lwp_watchdog.h>
int tf_host_post(unsigned int kind, unsigned int index, const void *cfg64);
extern volatile int tf_host_waiting;   /* tf_main.c: vigilar el aviso de la Pi */
extern volatile int tf_host_pct;       /* tf_main.c: % del envio que escribe la Pi, -1 si nada */
#include <naomi/message/packet.h>
#define L_SELECTION 0x1000
#define L_LOAD_SETTINGS 0x1001
#define L_LOAD_SETTINGS_ACK 0x1002
#define L_SAVE_CONFIG 0x1003
#define L_SAVE_CONFIG_ACK 0x1004
#define L_LOAD_SETTINGS_DATA 0x1005
#define L_SAVE_SETTINGS_DATA 0x1007
#define L_SAVE_SETTINGS_ACK 0x1008
#define L_LOAD_PROGRESS 0x1009
#define L_UNPACK_PROGRESS 0x100A
#define LQ 8
static struct { uint16_t type; uint8_t len; uint8_t data[8]; } lq[LQ];
static unsigned int lq_head, lq_tail;
static int l_waiting;            /* tras elegir juego: "la Pi esta preparando el juego" hasta que llegue */
static int l_loading = -1;       /* ultimo % pasado a la barra de carga (-1: aun en "preparando") */
static u64 l_last;

static void lq_push(uint16_t type, const void *data, unsigned int len)
{
    if (len > 8 || ((lq_tail + 1) % LQ) == lq_head) return;
    lq[lq_tail].type = type;
    lq[lq_tail].len = len;
    if (len) memcpy(lq[lq_tail].data, data, len);
    lq_tail = (lq_tail + 1) % LQ;
}

static int local_send(uint16_t type, void *data, unsigned int length)
{
    switch (type) {
    case L_SELECTION: {
        uint32_t idx = 0;
        if (length >= 4) memcpy(&idx, data, 4);
        tf_host_post(1, idx, 0);
        lq_push(L_UNPACK_PROGRESS, 0, 0);
        l_waiting = 1;
        tf_host_waiting = 1;
        l_last = gettime();
        break;
    }
    case L_LOAD_SETTINGS: {
        /* sin parches ni ajustes de EEPROM: juego (BE), 0 parches, sin forzar, 0 ajustes de sistema, 0 de juego */
        uint8_t d[8] = {0};
        if (length >= 4) memcpy(d, data, 4);
        lq_push(L_LOAD_SETTINGS_ACK, d, 4);
        lq_push(L_LOAD_SETTINGS_DATA, d, 8);
        break;
    }
    case L_SAVE_SETTINGS_DATA:
        lq_push(L_SAVE_SETTINGS_ACK, 0, 0);
        break;
    case L_SAVE_CONFIG:
        if (length >= 64) tf_host_post(2, 0, data);
        lq_push(L_SAVE_CONFIG_ACK, 0, 0);
        break;
    default:   /* salida de printf (MESSAGE_HOST_STDOUT...): no hay a quien mandarla */
        break;
    }
    return 0;
}

static int local_recv(uint16_t *type, void **data, unsigned int *length)
{
    /* Barra de carga como en NAOMI: la pantalla pasa a "Loading game" con LOAD_PROGRESS (tamano, hecho) y la barra
     * sigue a scratch1. Tamano 100 y hecho = el % que escribe la Pi. Los datos van en el orden de la CPU, como los
     * lee screens.c (memcpy). */
    if (l_waiting && tf_host_pct >= 0 && tf_host_pct != l_loading) {
        uint32_t d[2] = { 100, (uint32_t)tf_host_pct };
        if (l_loading < 0) lq_push(L_LOAD_PROGRESS, d, 8);
        packetlib_write_scratch1(d[1]);
        l_loading = tf_host_pct;
        l_last = gettime();
    }
    if (lq_head == lq_tail) {
        /* mientras la Pi manda el juego, seguir diciendo que "lo esta descomprimiendo" (o repetir el %) para que no
         * salte el error; al terminar, la Pi escribe TFGO y el menu se reinicia (tf_main.c) */
        if (l_waiting && ticks_to_millisecs(gettime() - l_last) >= 1000) {
            l_last = gettime();
            if (l_loading < 0) {
                lq_push(L_UNPACK_PROGRESS, 0, 0);
            } else {
                uint32_t d[2] = { 100, (uint32_t)l_loading };
                lq_push(L_LOAD_PROGRESS, d, 8);
            }
        } else {
            return -5;
        }
    }
    *type = lq[lq_head].type;
    *length = lq[lq_head].len;
    *data = 0;
    if (lq[lq_head].len) {
        *data = malloc(lq[lq_head].len);
        memcpy(*data, lq[lq_head].data, lq[lq_head].len);
    }
    lq_head = (lq_head + 1) % LQ;
    return 0;
}

#define MESSAGE_HEADER_LENGTH 8
#define MAX_MESSAGE_DATA_LENGTH (MAX_PACKET_LENGTH - MESSAGE_HEADER_LENGTH)
#define MESSAGE_ID_LOC 0
#define MESSAGE_SEQ_LOC 2
#define MESSAGE_LEN_LOC 4
#define MESSAGE_LOC_LOC 6
#define MESSAGE_DATA_LOC 8

void message_init()
{
    uint32_t old_interrupts = irq_disable();

    // Initialize high-level message library.
    packetlib_init();

    // Set info about our state so the host can coordinate.
    uint32_t config = CONFIG_MESSAGE_EXISTS;
#ifdef FEATURE_ZLIB
    config |= CONFIG_MESSAGE_HAS_ZLIB;
#endif
    packetlib_set_config(config);

    irq_restore(old_interrupts);
}

void message_free()
{
    uint32_t old_interrupts = irq_disable();
    packetlib_free();
    irq_restore(old_interrupts);
}

int message_send(uint16_t type, void * data, unsigned int length)
{
    return local_send(type, data, length);   /* osm-triforce: ver "Pi local" arriba */
    uint8_t buffer[MAX_PACKET_LENGTH];
    static uint16_t sequence = 1;

    if (length > MAX_MESSAGE_LENGTH)
    {
        return -3;
    }

    // We always want to run this loop at least one time, so we can send
    // packets of 0 bytes in length.
    for (unsigned int loc = 0; (loc == 0 || loc < length); loc += MAX_MESSAGE_DATA_LENGTH)
    {
        unsigned int packet_len = length - loc;
        if (packet_len > MAX_MESSAGE_DATA_LENGTH)
        {
            packet_len = MAX_MESSAGE_DATA_LENGTH;
        }

        // Set up packet type in header.
        le16_put(&buffer[MESSAGE_ID_LOC], type);

        // Set up sequence number in header.
        le16_put(&buffer[MESSAGE_SEQ_LOC], sequence);

        // Set up packet length in header.
        le16_put(&buffer[MESSAGE_LEN_LOC], length);

        // Set up current packet location in header.
        le16_put(&buffer[MESSAGE_LOC_LOC], loc);

        if (packet_len > 0)
        {
            // Finally, copy the data in.
            memcpy(&buffer[MESSAGE_DATA_LOC], ((uint8_t *)data) + loc, packet_len);
        }

        // Now, send the packet.
        if (packetlib_send(buffer, packet_len + MESSAGE_HEADER_LENGTH) != 0)
        {
            return -4;
        }
    }

    // We finished this packet, set the sequence number to something else for
    // the next packet.
    sequence ++;
    if (sequence == 0)
    {
        // Don't want sequence ID 0 for reassembly purposes.
        sequence = 1;
    }

    return 0;
}

int message_recv(uint16_t *type, void ** data, unsigned int *length)
{
    return local_recv(type, data, length);   /* osm-triforce: ver "Pi local" arriba */
    // Figure out if there is a packet worth assembling. This is a really gross,
    // inefficient algorithm, but whatever its good enough for now.
    uint8_t *reassembled_data = 0;
    int success = -5;
    uint16_t seen_packet_sequences[MAX_OUTSTANDING_PACKETS];
    uint8_t *seen_positions[MAX_OUTSTANDING_PACKETS];
    uint16_t seen_packet_lengths[MAX_OUTSTANDING_PACKETS];
    memset(seen_packet_sequences, 0, sizeof(uint16_t) * MAX_OUTSTANDING_PACKETS);
    memset(seen_positions, 0, sizeof(uint8_t *) * MAX_OUTSTANDING_PACKETS);
    memset(seen_packet_lengths, 0, sizeof(uint16_t) * MAX_OUTSTANDING_PACKETS);

    // Start by initializing outputs
    *type = 0;
    *data = 0;
    *length = 0;

    for (unsigned int pkt = 0; pkt < MAX_OUTSTANDING_PACKETS; pkt++)
    {
        // Grab the potential packet we could receive.
        unsigned int pkt_length = 0;
        uint8_t *pkt_data = packetlib_peek(pkt, &pkt_length);
        if (pkt_data == 0)
        {
            // No data for this packet.
            continue;
        }
        if (pkt_length < MESSAGE_HEADER_LENGTH)
        {
            // Toss bogus packet.
            packetlib_discard(pkt);
            continue;
        }

        // Grab the sequence number from this packet.
        uint16_t sequence;
        int index = -1;
        sequence = le16_get(&pkt_data[MESSAGE_SEQ_LOC]);

        if (sequence == 0)
        {
            // Toss bogus packet.
            packetlib_discard(pkt);
            continue;
        }

        // Grab the length and needed total packets for this packet.
        uint16_t msg_length;
        msg_length = le16_get(&pkt_data[MESSAGE_LEN_LOC]);
        unsigned int num_packets_needed = (msg_length + (MAX_MESSAGE_DATA_LENGTH - 1)) / MAX_MESSAGE_DATA_LENGTH;

        // Find the positions data for this sequence.
        for (unsigned int i = 0; i < MAX_OUTSTANDING_PACKETS; i++)
        {
            if (seen_packet_sequences[i] == sequence)
            {
                index = i;
                break;
            }
            if (seen_packet_sequences[i] == 0)
            {
                // The index doesn't exist, lets create it.
                index = i;

                // Calculate how many parts of the message we need to see.
                seen_packet_sequences[index] = sequence;
                seen_packet_lengths[index] = msg_length;
                if (num_packets_needed > 0)
                {
                    seen_positions[index] = malloc(num_packets_needed);
                    if (seen_positions[index] != 0)
                    {
                        memset(seen_positions[index], 0, num_packets_needed);
                    }
                    else
                    {
                        for (unsigned int k = 0; k < MAX_OUTSTANDING_PACKETS; k++)
                        {
                            if (seen_positions[k])
                            {
                                free(seen_positions[k]);
                            }
                        }

                        return -7;
                    }
                }
                break;
            }
        }

        if (num_packets_needed > 0 && index >= 0)
        {
            // Now, mark the particular portion of this packet as present.
            uint16_t location;
            location = le16_get(&pkt_data[MESSAGE_LOC_LOC]);
            seen_positions[index][location / MAX_MESSAGE_DATA_LENGTH] = 1;
        }
    }

    // Now that we've gathered up which packets we have, see if any packets
    // we care about are fully received.
    for (unsigned int index = 0; index < MAX_OUTSTANDING_PACKETS; index++)
    {
        if (seen_packet_sequences[index] == 0)
        {
            // We ran out of packet sequences we're tracking.
            break;
        }

        unsigned int num_packets_needed = (seen_packet_lengths[index] + (MAX_MESSAGE_DATA_LENGTH - 1)) / MAX_MESSAGE_DATA_LENGTH;
        int ready = 1;

        for (unsigned int i = 0; i < num_packets_needed; i++)
        {
            if (!seen_positions[index][i])
            {
                // This packet is not ready.
                ready = 0;
                break;
            }
        }

        if (ready)
        {
            // This packet is ready!
            if (seen_packet_lengths[index] > 0)
            {
                reassembled_data = malloc(seen_packet_lengths[index]);
                if (reassembled_data == 0)
                {
                    for (unsigned int k = 0; k < MAX_OUTSTANDING_PACKETS; k++)
                    {
                        if (seen_positions[k])
                        {
                            free(seen_positions[k]);
                        }
                    }

                    return -7;
                }
            }
            *data = reassembled_data;
            *length = seen_packet_lengths[index];

            for (unsigned int pkt = 0; pkt < MAX_OUTSTANDING_PACKETS; pkt++)
            {
                // Grab the potential packet we could receive.
                unsigned int pkt_length = 0;
                uint8_t *pkt_data = packetlib_peek(pkt, &pkt_length);
                if (pkt_data == 0 || pkt_length < MESSAGE_HEADER_LENGTH)
                {
                    // No data for this packet.
                    continue;
                }

                // Grab the sequence number from this packet.
                uint16_t sequence;
                sequence = le16_get(&pkt_data[MESSAGE_SEQ_LOC]);

                if (sequence != seen_packet_sequences[index])
                {
                    // This packet is not one of the ones we're after.
                    continue;
                }

                // Grab the type from this packet. This is inefficient since we
                // only need to do it once, but whatever. Its two whole bytes and
                // this entire reassembly algorithm could use work.
                *type = le16_get(&pkt_data[MESSAGE_ID_LOC]);

                if (seen_packet_lengths[index] > 0)
                {
                    // Grab the location from this packet, so we can copy it into
                    // the right spot in the destination.
                    uint16_t location;
                    location = le16_get(&pkt_data[MESSAGE_LOC_LOC]);

                    // Actually copy it.
                    memcpy(reassembled_data + location, &pkt_data[MESSAGE_DATA_LOC], pkt_length - MESSAGE_HEADER_LENGTH);
                }

                // We don't need this packet anymore, since we received it.
                packetlib_discard(pkt);
            }

            // We finished assembling the packet, lets return it!
            success = 0;
            break;
        }
    }

    // Need to free a bunch of stuff.
    for (unsigned int index = 0; index < MAX_OUTSTANDING_PACKETS; index++)
    {
        if (seen_positions[index])
        {
            free(seen_positions[index]);
        }
    }

#ifdef FEATURE_ZLIB
    // Now, possibly decompress the data.
    if (success == 0 && (*data) != 0 && (*length) >= 4 && ((*type) & 0x8000) != 0)
    {
        unsigned int decompressed_length;
        uint8_t *decompressed_data;
        unsigned int compressed_length = *length;
        uint8_t *compressed_data = (uint8_t *)(*data);

        decompressed_length = le32_get(&compressed_data[0]);
        decompressed_data = malloc(decompressed_length);
        if (decompressed_data != 0)
        {
            if (zlib_decompress(&compressed_data[4], compressed_length - 4, decompressed_data, decompressed_length) == 0)
            {
                free(compressed_data);
                *data = decompressed_data;
                *length = decompressed_length;
                *type = ((*type) & 0x7FFF);
            }
            else
            {
                free(compressed_data);
                free(decompressed_data);
                *type = 0;
                *data = 0;
                *length = 0;

                // Failed to decompress somehow.
                success = -6;
            }
        }
        else
        {
            free(compressed_data);
            *type = 0;
            *data = 0;
            *length = 0;

            // Failed to decompress due to out of memory.
            success = -7;
        }
    }
#endif

    // Return the possibly reassembled packet.
    return success;
}

#define MESSAGE_HOST_STDOUT 0x7FFE
#define MESSAGE_HOST_STDERR 0x7FFF

#define MAX_CONSOLE_MESSAGE 512
static char *stdout_buffer = 0;
static char *stderr_buffer = 0;

static int __flush(char *buffer, unsigned int length, uint16_t message)
{
    if (length == MAX_CONSOLE_MESSAGE || (length > 0 && buffer[length - 1] == '\n'))
    {
        // Just send it now!
        message_send(message, buffer, length);
        memset(buffer, 0, MAX_CONSOLE_MESSAGE + 1);
        length = 0;
    }

    return length;
}

/* osm-triforce: sin redireccion de printf a la Pi (libogc no tiene hook_stdio_calls). */
void message_stdio_redirect_init() {}
void message_stdio_redirect_free() {}
