#include "hos.h"

#define DAY (24 * HOS_HOUR)
#define DRIVE_LIMIT (11 * HOS_HOUR)
#define WINDOW_LIMIT (14 * HOS_HOUR)
#define BREAK_AFTER (8 * HOS_HOUR)
#define BREAK_LEN (30 * 60)
#define RESET_OFF (10 * HOS_HOUR)
#define RESTART_OFF (34 * HOS_HOUR)

static int64_t min64(int64_t a, int64_t b) { return a < b ? a : b; }
static int64_t max64(int64_t a, int64_t b) { return a > b ? a : b; }

static int is_off(hos_status_t s) { return s == HOS_OFF_DUTY || s == HOS_SLEEPER; }

/* Start of the home terminal day that contains t. */
static int64_t day_start(int64_t t, int64_t offset)
{
    int64_t local = t + offset;
    int64_t d = local / DAY;
    if (local % DAY < 0)
        d--;
    return d * DAY - offset;
}

const char *hos_status_name(hos_status_t s)
{
    switch (s) {
    case HOS_OFF_DUTY: return "off_duty";
    case HOS_SLEEPER: return "sleeper";
    case HOS_DRIVING: return "driving";
    case HOS_ON_DUTY: return "on_duty";
    }
    return "unknown";
}

hos_result_t hos_compute(const hos_event_t *log, size_t n, int64_t now,
                         const hos_rules_t *rules, hos_clocks_t *out)
{
    if (!rules || !out || (n > 0 && !log))
        return HOS_EINVAL;
    for (size_t i = 0; i < n; i++) {
        if (log[i].status < HOS_OFF_DUTY || log[i].status > HOS_ON_DUTY)
            return HOS_EINVAL;
        if (log[i].t > now || (i > 0 && log[i].t < log[i - 1].t))
            return HOS_EORDER;
    }

    int64_t shift_start = -1;
    int64_t drive_shift = 0;       /* driving since the shift opened */
    int64_t drive_since_break = 0; /* driving since the last 30-minute break */
    int64_t off_run = 0;           /* consecutive off duty or sleeper */
    int64_t nondrive_run = 0;      /* consecutive time not driving */
    int64_t restart_at = INT64_MIN;
    uint32_t viol = 0;

    for (size_t i = 0; i < n; i++) {
        int64_t a = log[i].t;
        int64_t b = i + 1 < n ? log[i + 1].t : now;
        int64_t d = b - a;
        hos_status_t s = log[i].status;

        if (is_off(s)) {
            if (off_run < RESTART_OFF && off_run + d >= RESTART_OFF)
                restart_at = a + (RESTART_OFF - off_run);
            off_run += d;
            nondrive_run += d;
            if (off_run >= RESET_OFF) {
                shift_start = -1;
                drive_shift = 0;
                drive_since_break = 0;
            }
            if (nondrive_run >= BREAK_LEN)
                drive_since_break = 0;
            continue;
        }

        off_run = 0;
        if (shift_start < 0)
            shift_start = a;

        if (s == HOS_ON_DUTY) {
            nondrive_run += d;
            if (nondrive_run >= BREAK_LEN)
                drive_since_break = 0;
            continue;
        }

        /* Driving. */
        nondrive_run = 0;
        drive_shift += d;
        drive_since_break += d;
        if (drive_shift > DRIVE_LIMIT)
            viol |= HOS_VIOL_DRIVE_11;
        if (drive_since_break > BREAK_AFTER)
            viol |= HOS_VIOL_BREAK_30;
        if (b > shift_start + WINDOW_LIMIT)
            viol |= HOS_VIOL_WINDOW_14;
    }

    /* Cycle: on-duty time in the last 7 or 8 home terminal days,
     * counting only time after the last 34-hour restart. */
    int days = rules->cycle == HOS_CYCLE_60_7 ? 7 : 8;
    int64_t limit = (rules->cycle == HOS_CYCLE_60_7 ? 60 : 70) * (int64_t)HOS_HOUR;
    int64_t from = day_start(now, rules->day_start_offset) - (int64_t)(days - 1) * DAY;
    from = max64(from, restart_at);
    int64_t on_duty = 0;
    for (size_t i = 0; i < n; i++) {
        if (is_off(log[i].status))
            continue;
        int64_t a = max64(log[i].t, from);
        int64_t b = i + 1 < n ? log[i + 1].t : now;
        if (b > a)
            on_duty += b - a;
    }

    if (shift_start < 0) {
        out->drive_left = DRIVE_LIMIT;
        out->window_left = WINDOW_LIMIT;
        out->until_break = BREAK_AFTER;
    } else {
        out->drive_left = DRIVE_LIMIT - drive_shift;
        out->window_left = shift_start + WINDOW_LIMIT - now;
        out->until_break = BREAK_AFTER - drive_since_break;
    }
    out->cycle_left = limit - on_duty;
    out->can_drive = max64(0, min64(min64(out->drive_left, out->window_left),
                                    min64(out->until_break, out->cycle_left)));
    out->shift_start = shift_start;
    out->off_run = off_run;
    out->violations = viol;
    return HOS_OK;
}
