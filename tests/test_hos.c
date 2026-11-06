#include <stdio.h>

#include "../src/hos/hos.h"

#define H HOS_HOUR
#define M 60
#define DAY (24 * H)
#define T0 ((int64_t)20000 * DAY) /* a UTC midnight */

static int failures;

#define EXPECT_EQ(got, want)                                                   \
    do {                                                                       \
        long long g_ = (got), w_ = (want);                                     \
        if (g_ != w_) {                                                        \
            printf("  FAIL %s:%d: %s = %lld, want %lld\n", __FILE__, __LINE__, \
                   #got, g_, w_);                                              \
            failures++;                                                        \
        }                                                                      \
    } while (0)

static const hos_rules_t RULES = {HOS_CYCLE_70_8, 0};

static hos_clocks_t run(const hos_event_t *log, size_t n, int64_t now)
{
    hos_clocks_t c;
    if (hos_compute(log, n, now, &RULES, &c) != HOS_OK) {
        printf("  FAIL: hos_compute returned an error\n");
        failures++;
    }
    return c;
}

static void test_empty_log(void)
{
    hos_clocks_t c = run(NULL, 0, T0);
    EXPECT_EQ(c.drive_left, 11 * H);
    EXPECT_EQ(c.window_left, 14 * H);
    EXPECT_EQ(c.until_break, 8 * H);
    EXPECT_EQ(c.cycle_left, 70 * H);
    EXPECT_EQ(c.can_drive, 8 * H);
    EXPECT_EQ(c.shift_start, -1);
}

static void test_break_due_after_8h_driving(void)
{
    hos_event_t log[] = {
        {T0 + 6 * H, HOS_ON_DUTY},
        {T0 + 7 * H, HOS_DRIVING},
    };
    hos_clocks_t c = run(log, 2, T0 + 15 * H);
    EXPECT_EQ(c.drive_left, 3 * H);
    EXPECT_EQ(c.window_left, 5 * H);
    EXPECT_EQ(c.until_break, 0);
    EXPECT_EQ(c.can_drive, 0);
    EXPECT_EQ(c.violations, 0);
}

static void test_on_duty_counts_as_break(void)
{
    hos_event_t log[] = {
        {T0 + 6 * H, HOS_ON_DUTY},
        {T0 + 7 * H, HOS_DRIVING},
        {T0 + 15 * H, HOS_ON_DUTY},
        {T0 + 15 * H + 30 * M, HOS_DRIVING},
    };
    hos_clocks_t c = run(log, 4, T0 + 17 * H + 30 * M);
    EXPECT_EQ(c.drive_left, 1 * H);
    EXPECT_EQ(c.until_break, 6 * H);
    EXPECT_EQ(c.window_left, 2 * H + 30 * M);
    EXPECT_EQ(c.can_drive, 1 * H);
}

static void test_short_break_does_not_count(void)
{
    hos_event_t log[] = {
        {T0, HOS_DRIVING},
        {T0 + 7 * H, HOS_OFF_DUTY},
        {T0 + 7 * H + 20 * M, HOS_DRIVING},
    };
    hos_clocks_t c = run(log, 3, T0 + 9 * H + 20 * M);
    EXPECT_EQ(c.until_break, -1 * H);
    EXPECT_EQ(c.violations, HOS_VIOL_BREAK_30);
}

static void test_11h_violation(void)
{
    hos_event_t log[] = {
        {T0, HOS_DRIVING},
        {T0 + 8 * H, HOS_OFF_DUTY},
        {T0 + 8 * H + 30 * M, HOS_DRIVING},
    };
    hos_clocks_t c = run(log, 3, T0 + 12 * H);
    EXPECT_EQ(c.drive_left, -30 * M);
    EXPECT_EQ(c.violations, HOS_VIOL_DRIVE_11);
}

static void test_14h_window_keeps_running_off_duty(void)
{
    /* 5 hours off duty does not pause the 14-hour window. */
    hos_event_t log[] = {
        {T0 + 6 * H, HOS_ON_DUTY},
        {T0 + 7 * H, HOS_OFF_DUTY},
        {T0 + 12 * H, HOS_DRIVING},
        {T0 + 16 * H, HOS_ON_DUTY},
        {T0 + 16 * H + 30 * M, HOS_DRIVING},
    };
    hos_clocks_t c = run(log, 5, T0 + 21 * H);
    EXPECT_EQ(c.window_left, -1 * H);
    EXPECT_EQ(c.violations, HOS_VIOL_WINDOW_14);
}

static void test_10h_off_resets_shift(void)
{
    hos_event_t log[] = {
        {T0, HOS_DRIVING},
        {T0 + 10 * H, HOS_OFF_DUTY},
        {T0 + 14 * H, HOS_SLEEPER}, /* off + sleeper combine */
    };
    hos_clocks_t c = run(log, 3, T0 + 20 * H);
    EXPECT_EQ(c.shift_start, -1);
    EXPECT_EQ(c.drive_left, 11 * H);
    EXPECT_EQ(c.off_run, 10 * H);

    /* At 9h59m off, the old shift is still open. */
    c = run(log, 3, T0 + 19 * H + 59 * M);
    EXPECT_EQ(c.shift_start, T0);
    EXPECT_EQ(c.drive_left, 1 * H);
}

/* Seven days with 10 hours on duty each, starting at 06:00. */
static size_t seven_days(hos_event_t *log)
{
    size_t n = 0;
    for (int d = 0; d < 7; d++) {
        log[n++] = (hos_event_t){T0 + d * DAY + 6 * H, HOS_ON_DUTY};
        log[n++] = (hos_event_t){T0 + d * DAY + 7 * H, HOS_DRIVING};
        log[n++] = (hos_event_t){T0 + d * DAY + 16 * H, HOS_OFF_DUTY};
    }
    return n;
}

static void test_70h_cycle(void)
{
    hos_event_t log[21];
    size_t n = seven_days(log);

    hos_clocks_t c = run(log, n, T0 + 7 * DAY + 5 * H); /* day 8, 05:00 */
    EXPECT_EQ(c.cycle_left, 0);
    EXPECT_EQ(c.can_drive, 0);

    /* An hour on duty on day 8 keeps the off time under 34 hours, so
     * there is no restart. On day 9, day 1 drops out of the window. */
    hos_event_t more[23];
    for (size_t i = 0; i < n; i++)
        more[i] = log[i];
    more[n] = (hos_event_t){T0 + 7 * DAY + 6 * H, HOS_ON_DUTY};
    more[n + 1] = (hos_event_t){T0 + 7 * DAY + 7 * H, HOS_OFF_DUTY};
    c = run(more, n + 2, T0 + 8 * DAY + 5 * H);
    EXPECT_EQ(c.cycle_left, 9 * H);
    EXPECT_EQ(c.can_drive, 8 * H);
    EXPECT_EQ(c.shift_start, -1);
}

static void test_60h_cycle(void)
{
    hos_event_t log[21];
    size_t n = seven_days(log);
    hos_rules_t r = {HOS_CYCLE_60_7, 0};
    hos_clocks_t c;
    /* Day 7 evening: days 1 to 7 are in the window, 70 hours. */
    hos_compute(log, n, T0 + 6 * DAY + 20 * H, &r, &c);
    EXPECT_EQ(c.cycle_left, -10 * H);
}

static void test_34h_restart(void)
{
    hos_event_t log[22];
    size_t n = seven_days(log);
    /* Day 7 ends off duty at 16:00; 34 hours later is day 9, 02:00. */
    log[n++] = (hos_event_t){T0 + 8 * DAY + 2 * H, HOS_ON_DUTY};
    hos_clocks_t c = run(log, n, T0 + 8 * DAY + 3 * H);
    EXPECT_EQ(c.cycle_left, 69 * H);

    /* One minute short of 34 hours: no restart. Day 2 to 7 still count. */
    log[n - 1].t = T0 + 8 * DAY + 2 * H - M;
    c = run(log, n, T0 + 8 * DAY + 3 * H);
    EXPECT_EQ(c.cycle_left, 70 * H - 60 * H - (1 * H + M));
}

static void test_day_start_offset(void)
{
    /* One hour on duty at 01:00 UTC on days 1 to 8 (gaps under 34 hours).
     * With the home terminal at UTC-5, each day starts at 05:00 UTC. */
    hos_event_t log[16];
    for (int d = 0; d < 8; d++) {
        log[2 * d] = (hos_event_t){T0 + d * DAY + 1 * H, HOS_ON_DUTY};
        log[2 * d + 1] = (hos_event_t){T0 + d * DAY + 2 * H, HOS_OFF_DUTY};
    }
    hos_rules_t r = {HOS_CYCLE_70_8, -5 * H};
    hos_clocks_t c;
    /* At 04:00 UTC on day 8 the home day is still day 7, so all 8 count. */
    hos_compute(log, 16, T0 + 7 * DAY + 4 * H, &r, &c);
    EXPECT_EQ(c.cycle_left, 62 * H);
    /* At 06:00 UTC a new home day has begun and day 1 drops out. */
    hos_compute(log, 16, T0 + 7 * DAY + 6 * H, &r, &c);
    EXPECT_EQ(c.cycle_left, 63 * H);
}

static void test_errors(void)
{
    hos_clocks_t c;
    hos_event_t unsorted[] = {{T0 + H, HOS_DRIVING}, {T0, HOS_OFF_DUTY}};
    EXPECT_EQ(hos_compute(unsorted, 2, T0 + 2 * H, &RULES, &c), HOS_EORDER);
    hos_event_t future[] = {{T0 + H, HOS_DRIVING}};
    EXPECT_EQ(hos_compute(future, 1, T0, &RULES, &c), HOS_EORDER);
    hos_event_t bad[] = {{T0, (hos_status_t)9}};
    EXPECT_EQ(hos_compute(bad, 1, T0 + H, &RULES, &c), HOS_EINVAL);
    EXPECT_EQ(hos_compute(NULL, 1, T0, &RULES, &c), HOS_EINVAL);
    EXPECT_EQ(hos_compute(NULL, 0, T0, NULL, &c), HOS_EINVAL);
}

int main(void)
{
    struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        {"empty log", test_empty_log},
        {"break due after 8h driving", test_break_due_after_8h_driving},
        {"on duty counts as break", test_on_duty_counts_as_break},
        {"short break does not count", test_short_break_does_not_count},
        {"11h violation", test_11h_violation},
        {"14h window keeps running off duty", test_14h_window_keeps_running_off_duty},
        {"10h off resets shift", test_10h_off_resets_shift},
        {"70h cycle", test_70h_cycle},
        {"60h cycle", test_60h_cycle},
        {"34h restart", test_34h_restart},
        {"day start offset", test_day_start_offset},
        {"errors", test_errors},
    };
    size_t count = sizeof tests / sizeof tests[0];
    for (size_t i = 0; i < count; i++) {
        int before = failures;
        tests[i].fn();
        printf("%s %s\n", failures == before ? "ok  " : "FAIL", tests[i].name);
    }
    printf("%zu tests, %d failed checks\n", count, failures);
    return failures != 0;
}
