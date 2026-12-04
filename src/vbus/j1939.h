/*
 * The SAE J1939 messages CoDriver RT reads, and the UDP packet format the
 * drive simulator uses to deliver them to the QNX target.
 *
 * Pure C11 with no OS calls, shared by vbusd on QNX and the host tests.
 * Signal positions follow J1939-71 (byte numbers there start at 1).
 */
#ifndef J1939_H
#define J1939_H

#include <stddef.h>
#include <stdint.h>

#define J1939_PGN_EBC1 61441u  /* 0xF001 brake pedal position */
#define J1939_PGN_EEC1 61444u  /* 0xF004 engine speed */
#define J1939_PGN_VDC2 61449u  /* 0xF009 longitudinal acceleration */
#define J1939_PGN_ACC1 65135u  /* 0xFE6F forward vehicle speed, distance */
#define J1939_PGN_CCVS1 65265u /* 0xFEF1 wheel-based vehicle speed */
#define J1939_PGN_VDHR 65217u  /* 0xFEC1 high-resolution total vehicle distance */
#define J1939_PGN_LFE 65266u   /* 0xFEF2 fuel economy (liquid) */
#define J1939_PGN_DD 65276u    /* 0xFEFC dash display: fuel level */

/* Bits in j1939_signals_t.valid. */
#define J1939_SIG_SPEED (1u << 0)
#define J1939_SIG_RPM (1u << 1)
#define J1939_SIG_BRAKE (1u << 2)
#define J1939_SIG_LEAD_SPEED (1u << 3)
#define J1939_SIG_LEAD_DIST (1u << 4)
#define J1939_SIG_ACCEL (1u << 5)
#define J1939_SIG_DIST (1u << 6)
#define J1939_SIG_ECON (1u << 7)
#define J1939_SIG_FUEL (1u << 8)

typedef struct {
    uint32_t valid;     /* J1939_SIG_* present in the last decoded frame */
    double speed_kmh;   /* CCVS1 bytes 2-3, 1/256 km/h */
    double engine_rpm;  /* EEC1 bytes 4-5, 0.125 rpm */
    double brake_pct;   /* EBC1 byte 2, 0.4 % */
    double lead_kmh;    /* ACC1 byte 1, 1 km/h */
    double lead_m;      /* ACC1 byte 2, 1 m */
    double accel_mps2;  /* VDC2 byte 8, 0.1 m/s2, offset -12.5 */
    double distance_km; /* VDHR bytes 1-4, 5 m */
    double econ_kmpl;   /* LFE bytes 5-6, average fuel economy, 1/512 km/L */
    double fuel_pct;    /* DD byte 2, fuel level 1, 0.4 % */
} j1939_signals_t;

/* PGN of a 29-bit identifier (destination address removed for PDU1). */
uint32_t j1939_pgn(uint32_t can_id);
uint8_t j1939_source(uint32_t can_id);
uint32_t j1939_can_id(uint8_t priority, uint32_t pgn, uint8_t source);

/* Decodes a known PGN into s and sets s->valid to the signals it carried.
 * Signals marked "not available" (0xFF / 0xFFFF) are left out.
 * Returns 1 for a known PGN, 0 for an unknown one, -1 for a short frame. */
int j1939_decode(uint32_t can_id, const uint8_t *data, size_t dlc,
                 j1939_signals_t *s);

/* Encodes the signals of one PGN from s (fields outside s->valid are sent
 * as "not available"). Returns 0, or -1 for an unknown PGN. */
int j1939_encode(uint32_t pgn, const j1939_signals_t *s, uint8_t data[8]);

/*
 * UDP packet (little endian):
 *   0  u8[2] magic "VB"
 *   2  u8    version (1)
 *   3  u8    type (VBUS_PKT_*)
 *   4  u32   sequence number
 *   8  i64   time, microseconds since the UTC epoch (scenario clock)
 *  16  payload:
 *      CAN:  u32 29-bit id, u8 dlc, u8[3] zero, u8[8] data     (32 bytes total)
 *      DUTY: u8 hos_status_t, u8[7] zero                      (24 bytes total)
 *      MARK: u8 length, then that many bytes of UTF-8 text    (17 + length)
 */
#define VBUS_MAGIC0 'V'
#define VBUS_MAGIC1 'B'
#define VBUS_VERSION 1
#define VBUS_MAX_PKT 300
#define VBUS_MAX_TEXT 255

typedef enum { VBUS_PKT_CAN = 1, VBUS_PKT_DUTY = 2, VBUS_PKT_MARK = 3 } vbus_type_t;

typedef struct {
    vbus_type_t type;
    uint32_t seq;
    int64_t t_us;
    uint32_t can_id;
    uint8_t dlc;
    uint8_t data[8];
    uint8_t duty;
    uint8_t text_len;
    char text[VBUS_MAX_TEXT + 1]; /* NUL-terminated */
} vbus_pkt_t;

/* Returns the packet length, or -1 if buf is too small or p is invalid. */
int vbus_pkt_encode(const vbus_pkt_t *p, uint8_t *buf, size_t cap);
/* Returns 0, or -1 for a malformed packet. */
int vbus_pkt_decode(const uint8_t *buf, size_t len, vbus_pkt_t *p);

#endif
