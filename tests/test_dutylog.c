#include <stdio.h>
#include <string.h>

#include "../src/dutylog/dutylog.h"

static int failures;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);    \
            failures++;                                                 \
        }                                                               \
    } while (0)

static void hex(const uint8_t *h, char *out)
{
    for (int i = 0; i < SHA256_LEN; i++)
        sprintf(out + 2 * i, "%02x", h[i]);
}

static int sha_matches(const char *msg, size_t reps, const char *want)
{
    sha256_ctx c;
    uint8_t h[SHA256_LEN];
    char got[2 * SHA256_LEN + 1];
    sha256_init(&c);
    for (size_t i = 0; i < reps; i++)
        sha256_update(&c, msg, strlen(msg));
    sha256_final(&c, h);
    hex(h, got);
    return strcmp(got, want) == 0;
}

/* FIPS 180-4 / NIST test vectors. */
static void test_sha256_vectors(void)
{
    CHECK(sha_matches("", 1, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK(sha_matches("abc", 1, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK(sha_matches("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 1,
                      "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    CHECK(sha_matches("a", 1000000, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

#define N 6

static void build(dutylog_record_t *log)
{
    hos_status_t s[N] = {HOS_ON_DUTY, HOS_DRIVING, HOS_OFF_DUTY,
                         HOS_DRIVING, HOS_ON_DUTY, HOS_SLEEPER};
    for (int i = 0; i < N; i++)
        dutylog_append(i ? &log[i - 1] : NULL,
                       (hos_event_t){1700000000 + i * 3600, s[i]}, &log[i]);
}

static void test_intact_chain(void)
{
    dutylog_record_t log[N];
    build(log);
    CHECK(dutylog_verify(log, N) == N);
    CHECK(dutylog_verify(log, 0) == 0);
}

static void test_edited_status_detected(void)
{
    dutylog_record_t log[N];
    build(log);
    log[3].event.status = HOS_OFF_DUTY; /* driving rewritten as off duty */
    CHECK(dutylog_verify(log, N) == 3);
}

static void test_rehashed_edit_detected_downstream(void)
{
    dutylog_record_t log[N];
    build(log);
    /* A forger recomputes record 2's own hash; record 3 still points
     * at the old one. */
    dutylog_append(&log[1], (hos_event_t){log[2].event.t + 600, HOS_OFF_DUTY}, &log[2]);
    CHECK(dutylog_verify(log, N) == 3);
}

static void test_deleted_record_detected(void)
{
    dutylog_record_t log[N];
    build(log);
    memmove(&log[2], &log[3], (N - 3) * sizeof log[0]);
    CHECK(dutylog_verify(log, N - 1) == 2);
}

static void test_swapped_records_detected(void)
{
    dutylog_record_t log[N], tmp;
    build(log);
    tmp = log[1];
    log[1] = log[2];
    log[2] = tmp;
    CHECK(dutylog_verify(log, N) == 1);
}

int main(void)
{
    struct {
        const char *name;
        void (*fn)(void);
    } tests[] = {
        {"sha256 NIST vectors", test_sha256_vectors},
        {"intact chain verifies", test_intact_chain},
        {"edited status detected", test_edited_status_detected},
        {"rehashed edit detected downstream", test_rehashed_edit_detected_downstream},
        {"deleted record detected", test_deleted_record_detected},
        {"swapped records detected", test_swapped_records_detected},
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
