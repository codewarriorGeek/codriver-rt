/*
 * cabaudio's arbiter: one speaker, three levels.
 *
 *   SAFETY      hazard alerts (guardian)
 *   COMPLIANCE  hours-of-service warnings (hosd)
 *   ASSIST      the assistant's replies (brain)
 *
 * The speaker always plays the highest level that has audio queued. When a
 * higher level arrives while a lower one is playing, the lower one is cut at
 * the next chunk: an ASSIST reply is dropped (brain can say it again later),
 * a COMPLIANCE warning is rewound and replayed after the alert. Assistant
 * speech that is only queued when a safety alert starts is dropped too, and
 * none is accepted while an alert is queued or playing: it would otherwise
 * play straight after the alert, while the driver is still busy. A new
 * safety alert replaces one still queued or playing: the newest hazard is
 * the one the driver must hear.
 *
 * The playback thread pulls fixed-size chunks with arb_next(); the gaps are
 * filled with silence so the output stream never stops.
 *
 * Pure C11, no OS calls; tested on the host. Not thread-safe: cabaudio holds
 * a mutex around every call.
 */
#ifndef ARBITER_H
#define ARBITER_H

#include <stddef.h>
#include <stdint.h>

typedef enum { CAB_ASSIST = 0, CAB_COMPLIANCE = 1, CAB_SAFETY = 2, CAB_NLEVELS = 3 } cab_level_t;

const char *cab_level_name(int level);

typedef struct cab_seg {
    const int16_t *pcm;
    size_t n, pos;          /* samples, samples played */
    int owned;              /* free(pcm) when done */
    uint64_t t_event_ns;    /* when the triggering event happened, 0 if none */
    char name[32];
    struct cab_seg *next;
} cab_seg_t;

typedef struct {
    cab_seg_t *head[CAB_NLEVELS], *tail[CAB_NLEVELS];
    int playing;            /* level of the segment being played, -1 when idle */
    uint32_t queued[CAB_NLEVELS];
    uint32_t preempts;      /* times a higher level cut a lower one */
    uint32_t assist_cut;    /* ASSIST replies dropped or refused because of an alert */
    uint32_t safety_replaced; /* SAFETY alerts replaced by a newer one */
} cab_arb_t;

void arb_init(cab_arb_t *a);
void arb_free(cab_arb_t *a);

/* Queues n samples at level. With owned set, the arbiter frees pcm when it is
 * done with it (also on failure). Returns 1 if this will preempt the level
 * now playing, 0 if not, -1 on error, -2 for ASSIST audio refused because a
 * safety alert is queued or playing (counted in assist_cut). */
int arb_push(cab_arb_t *a, cab_level_t level, const int16_t *pcm, size_t n, int owned,
             uint64_t t_event_ns, const char *name);

/* Drops everything queued at level. Returns the segments dropped. */
int arb_flush(cab_arb_t *a, cab_level_t level);

typedef struct {
    int level;              /* level of the audio in this chunk, -1 for silence */
    int seg_start;          /* a segment started in this chunk */
    uint64_t t_event_ns;    /* of the first segment started, 0 if none */
    char name[32];          /* of the first segment started */
    int cut_level;          /* level that was cut for this chunk, -1 if none */
    size_t audio;           /* samples of audio; the rest of the chunk is silence */
} cab_chunk_t;

/* Fills out[0..n) with the next n samples. */
void arb_next(cab_arb_t *a, int16_t *out, size_t n, cab_chunk_t *info);

#endif
