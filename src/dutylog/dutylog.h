/*
 * Tamper-evident duty status log. Each record carries the SHA-256 of the
 * previous record, so editing, deleting or reordering any record breaks
 * every hash after it. Same idea as the ELD rule's integrity check
 * (49 CFR 395 subpart B appendix), kept simple for the demo.
 */
#ifndef DUTYLOG_H
#define DUTYLOG_H

#include <stddef.h>
#include <stdint.h>

#include "../hos/hos.h"
#include "sha256.h"

typedef struct {
    uint64_t seq;
    hos_event_t event;
    uint8_t prev[SHA256_LEN];
    uint8_t hash[SHA256_LEN];
} dutylog_record_t;

/* Fills seq, prev and hash for a new record after prev_rec (NULL for the
 * first record). */
void dutylog_append(const dutylog_record_t *prev_rec, hos_event_t event,
                    dutylog_record_t *out);

/* Returns n when the chain is intact, else the index of the first bad
 * record. */
size_t dutylog_verify(const dutylog_record_t *log, size_t n);

#endif
