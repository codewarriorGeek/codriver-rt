/*
 * Hours-of-service clocks for US property-carrying drivers (49 CFR 395.3).
 *
 * Pure C11 with no OS calls, so the same code runs in unit tests on the
 * host and inside hosd on QNX. All times are seconds (UTC epoch).
 *
 * Implemented: 11-hour driving limit, 14-hour window, 30-minute break
 * after 8 hours of driving, 60/7 and 70/8 cycles, 10-hour reset and
 * 34-hour restart. Not implemented: sleeper-berth split, adverse driving
 * extension, short-haul exceptions.
 */
#ifndef HOS_H
#define HOS_H

#include <stddef.h>
#include <stdint.h>

#define HOS_HOUR 3600

typedef enum {
    HOS_OFF_DUTY,
    HOS_SLEEPER,
    HOS_DRIVING,
    HOS_ON_DUTY, /* on duty, not driving */
} hos_status_t;

/* A duty status change at time t; it lasts until the next event. */
typedef struct {
    int64_t t;
    hos_status_t status;
} hos_event_t;

typedef enum {
    HOS_CYCLE_60_7,
    HOS_CYCLE_70_8,
} hos_cycle_t;

typedef struct {
    hos_cycle_t cycle;
    /* Home terminal day start as an offset from UTC midnight, in seconds
     * (for example -5 * HOS_HOUR for US Eastern standard time). */
    int64_t day_start_offset;
} hos_rules_t;

/* Violation flags, set when the log shows driving past a limit. */
#define HOS_VIOL_DRIVE_11 (1u << 0)
#define HOS_VIOL_WINDOW_14 (1u << 1)
#define HOS_VIOL_BREAK_30 (1u << 2)

typedef struct {
    int64_t drive_left;       /* 11-hour limit, may be negative */
    int64_t window_left;      /* 14-hour window, may be negative */
    int64_t until_break;      /* driving left before a 30-minute break */
    int64_t cycle_left;       /* 60/70-hour cycle, may be negative */
    int64_t can_drive;        /* min of the above, never below 0 */
    int64_t shift_start;      /* -1 when no shift is open */
    int64_t off_run;          /* current consecutive off-duty time */
    uint32_t violations;      /* HOS_VIOL_* found in the log */
} hos_clocks_t;

typedef enum {
    HOS_OK = 0,
    HOS_EINVAL = -1, /* NULL pointer or unknown status */
    HOS_EORDER = -2, /* events not in time order, or after now */
} hos_result_t;

/* Computes the clocks at time now from a log sorted by time. */
hos_result_t hos_compute(const hos_event_t *log, size_t n, int64_t now,
                         const hos_rules_t *rules, hos_clocks_t *out);

const char *hos_status_name(hos_status_t s);

#endif
