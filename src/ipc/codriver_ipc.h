/*
 * The interfaces between the CoDriver RT processes on QNX: resource manager
 * paths, devctl commands and pulse codes.
 *
 *   /dev/vehicle    vbusd     read-only vehicle state; pulses on updates
 *   /dev/cabaudio   cabaudio  the cab speaker: alerts by name, assistant PCM
 *   /dev/tts        ttsd      text to speech: write text, it is spoken at ASSIST level
 *   /dev/hos        hosd      hours-of-service clocks from the duty log
 *
 * Every call is a QNX message (devctl, read or write on the resource
 * manager), so the server thread runs at the caller's priority (priority
 * inheritance): guardian's alert request is served at guardian's priority,
 * brain's reply at brain's.
 */
#ifndef CODRIVER_IPC_H
#define CODRIVER_IPC_H

#include <devctl.h>
#include <sched.h>
#include <signal.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/neutrino.h>

#include "../hos/hos.h"
#include "../vbus/vstate.h"

#define VBUS_PATH "/dev/vehicle"
#define CAB_PATH "/dev/cabaudio"
#define TTS_PATH "/dev/tts"
#define HOS_PATH "/dev/hos"

/* vbusd: copy of the current vehicle state */
#define VBUS_DCMD_GET_STATE __DIOF(_DCMD_MISC, 0x40, vstate_t)
/* vbusd: deliver this event (a pulse, registered with MsgRegisterEvent on
 * the vbusd connection) after every vehicle frame */
#define VBUS_DCMD_NOTIFY __DIOT(_DCMD_MISC, 0x41, struct sigevent)

/* cabaudio sample format: 24 kHz mono 16-bit, the TTS native rate */
#define CAB_RATE 24000
#define CAB_CHUNK 480 /* 20 ms per output packet */

typedef struct {
    int32_t level;          /* cab_level_t */
    uint32_t pad;
    uint64_t t_event_ns;    /* CLOCK_MONOTONIC time of the cause, for latency; 0 if none */
    char clip[32];          /* pre-rendered clip name, e.g. "fcw" */
} cab_play_t;

typedef struct {
    int32_t playing;        /* cab_level_t, -1 idle */
    uint32_t alerts;        /* SAFETY segments started */
    uint32_t preempts;
    uint32_t assist_cut;
    uint32_t chunks;        /* output packets sent */
    uint32_t late_ticks;    /* playback ticks that ran more than one chunk late */
    uint64_t last_lat_ns;   /* cause to first alert audio sent, last SAFETY alert */
    uint64_t max_lat_ns;
    uint64_t sum_lat_ns;
    uint32_t queued_assist; /* ASSIST segments waiting or playing */
    uint32_t pad;
} cab_status_t;

/* cabaudio: queue a pre-rendered clip at a level */
#define CAB_DCMD_PLAY __DIOT(_DCMD_MISC, 0x50, cab_play_t)
/* cabaudio: drop everything queued at a level (int32_t) */
#define CAB_DCMD_FLUSH __DIOT(_DCMD_MISC, 0x51, int32_t)
/* cabaudio: counters */
#define CAB_DCMD_STATUS __DIOF(_DCMD_MISC, 0x52, cab_status_t)

/* write() on /dev/cabaudio queues raw PCM (CAB_RATE, mono, 16-bit) at the
 * ASSIST level: that is how brain speaks. */

/* ttsd: write() text (one utterance per write, at most TTS_MAX_TEXT bytes)
 * and it is spoken through cabaudio at ASSIST level, in order. */
#define TTS_MAX_TEXT 1024

typedef struct {
    uint32_t queued;        /* utterances waiting */
    uint32_t busy;          /* 1 while speaking */
    uint32_t spoken;
    uint32_t cancelled;
    double last_ttfa_ms;    /* text received to first audio sent to cabaudio */
    double last_rtf;        /* synthesis time / audio time */
    uint32_t cut;           /* utterances cut off by a higher-level message in cabaudio */
    uint32_t pad;
} tts_status_t;

/* ttsd: stop speaking, drop the queue, and flush cabaudio's ASSIST level */
#define TTS_DCMD_CANCEL __DION(_DCMD_MISC, 0x60)
#define TTS_DCMD_STATUS __DIOF(_DCMD_MISC, 0x61, tts_status_t)

/* hosd: the clocks now (scenario clock), from the duty log vbusd collects */
typedef struct {
    hos_clocks_t clocks;
    int64_t now;            /* UTC seconds the clocks were computed for */
    int32_t duty;           /* hos_status_t */
    uint32_t log_len;       /* duty records in the hash-chained log */
    uint32_t chain_ok;      /* 1 when the hash chain verifies */
    uint32_t valid;         /* 0 until the first duty record arrives */
} hos_report_t;
#define HOS_DCMD_GET __DIOF(_DCMD_MISC, 0x70, hos_report_t)

/* guardian: answers "how busy is the driver?" on a named channel
 * (name_open(GUARDIAN_NAME, 0), then MsgSend). A separate low-priority
 * thread serves it, so a query from brain never lowers the priority of the
 * thread that watches for hazards. */
#define GUARDIAN_NAME "codriver/guardian"
#define GUARDIAN_MSG_GET 0x1001 /* above _IO_MAX: not a system message */
typedef struct {
    uint16_t type;          /* GUARDIAN_MSG_GET */
    uint16_t zero;
} guardian_msg_t;
typedef struct {
    int32_t workload;       /* 1: high (hazard, hard braking, heavy braking, or just after) */
    int32_t fcw;            /* 1: forward collision warning active */
    int32_t stale;          /* 1: vehicle data stopped */
    uint32_t n_fcw;
    double ttc;             /* s, -1 if none */
} guardian_state_t;

/* brain: takes requests on a named channel (name_open(BRAIN_NAME, 0), then
 * MsgSend), so brain needs no network at all and the security policy can
 * deny it every socket. The payload is voiced's JSON event line. */
#define BRAIN_NAME "codriver/brain"
#define BRAIN_MSG_EVENT 0x1101
typedef struct {
    uint16_t type;          /* BRAIN_MSG_EVENT */
    uint16_t len;           /* bytes of json */
    char json[1020];
} brain_msg_t;

/* vbusd: transmit one CAN frame on the vehicle bus. Guarded by the custom
 * security-policy permission "vehicle send", which no assistant type has. */
typedef struct {
    uint32_t can_id;
    uint8_t dlc;
    uint8_t data[8];
    uint8_t pad[3];
} vbus_can_tx_t;
#define VBUS_DCMD_SEND_CAN __DIOT(_DCMD_MISC, 0x42, vbus_can_tx_t)

/* Pulse codes used inside the processes */
#define PULSE_TICK (_PULSE_CODE_MINAVAIL + 0)
#define PULSE_VBUS (_PULSE_CODE_MINAVAIL + 1)
#define PULSE_KICK (_PULSE_CODE_MINAVAIL + 2)

/* Priorities (SCHED_FIFO unless noted) */
#define PRIO_GUARDIAN 50
#define PRIO_CABAUDIO 45
#define PRIO_VBUSD 40
#define PRIO_HOSD 30

/* Latency-harness control (tools/harness): with CODRIVER_FLAT_PRIO=N in the
 * environment, every service and every pulse runs at the same priority N,
 * round-robin, and the sporadic budgets are off. That is the "naive" design
 * the harness compares against. Unset (the normal case) changes nothing. */
static inline int cd_flat(void)
{
    const char *e = getenv("CODRIVER_FLAT_PRIO");
    return e ? atoi(e) : 0;
}
static inline int cd_prio(int prio) { return cd_flat() ? cd_flat() : prio; }
static inline int cd_policy(int policy) { return cd_flat() ? SCHED_RR : policy; }

#endif
