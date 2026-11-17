/*
 * CoDriver RT voice-out wire format.
 *
 * The QNX target synthesises speech and streams the raw PCM to a listener
 * over UDP; on a real cab that listener is the audio codec, in the VM demo
 * it is the host speaker. This keeps the QNX side free of any sound driver:
 * it only has to produce samples and put them on a socket.
 *
 * Pure C11, no OS calls, shared by the QNX streamer and the host tests.
 * Little endian on the wire. One stream is START, then DATA packets in
 * sequence, then END. seq counts every packet in the stream from 0.
 *
 *   0  u8[2] magic "VA"
 *   2  u8    version (1)
 *   3  u8    type (PCM_START / PCM_DATA / PCM_END)
 *   4  u32   seq
 *   8  u32   sample_rate (START only, else 0)
 *  12  u8    channels    (START only, else 0)
 *  13  u8    bits        (START only, 16, else 0)
 *  14  u16   n_bytes     (DATA: PCM bytes that follow; else 0)
 *  16  ...   PCM payload (DATA only)
 */
#ifndef PCM_WIRE_H
#define PCM_WIRE_H

#include <stddef.h>
#include <stdint.h>

#define PCM_MAGIC0 'V'
#define PCM_MAGIC1 'A'
#define PCM_VERSION 1
#define PCM_HDR 16
#define PCM_MAX_PAYLOAD 1024        /* PCM bytes per DATA packet */
#define PCM_MAX_PKT (PCM_HDR + PCM_MAX_PAYLOAD)

typedef enum { PCM_START = 1, PCM_DATA = 2, PCM_END = 3 } pcm_type_t;

typedef struct {
    pcm_type_t type;
    uint32_t seq;
    uint32_t sample_rate; /* START */
    uint8_t channels;     /* START */
    uint8_t bits;         /* START */
    uint16_t n_bytes;     /* DATA: bytes in data[] */
    uint8_t data[PCM_MAX_PAYLOAD];
} pcm_pkt_t;

/* Returns the packet length written, or -1 if cap is too small or p invalid. */
int pcm_pkt_encode(const pcm_pkt_t *p, uint8_t *buf, size_t cap);
/* Returns 0, or -1 for a malformed packet. */
int pcm_pkt_decode(const uint8_t *buf, size_t len, pcm_pkt_t *p);

#endif
