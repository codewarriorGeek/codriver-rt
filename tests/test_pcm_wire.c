/* Round-trips the voice-out packets so the QNX streamer and the host player
 * cannot drift apart. */
#include <stdio.h>
#include <string.h>

#include "../src/audio/pcm_wire.h"

static int failures;

#define CHECK(cond)                                                  \
    do {                                                             \
        if (!(cond)) {                                               \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            failures++;                                              \
        }                                                            \
    } while (0)

static void test_start(void)
{
    pcm_pkt_t p = {0}, q;
    uint8_t buf[PCM_MAX_PKT];
    p.type = PCM_START;
    p.seq = 0;
    p.sample_rate = 24000;
    p.channels = 1;
    p.bits = 16;
    int n = pcm_pkt_encode(&p, buf, sizeof buf);
    CHECK(n == PCM_HDR);
    CHECK(pcm_pkt_decode(buf, (size_t)n, &q) == 0);
    CHECK(q.type == PCM_START && q.sample_rate == 24000 && q.channels == 1 && q.bits == 16);
}

static void test_data(void)
{
    pcm_pkt_t p = {0}, q;
    uint8_t buf[PCM_MAX_PKT];
    p.type = PCM_DATA;
    p.seq = 7;
    p.n_bytes = 320;
    for (int i = 0; i < 320; i++)
        p.data[i] = (uint8_t)(i * 3 + 1);
    int n = pcm_pkt_encode(&p, buf, sizeof buf);
    CHECK(n == PCM_HDR + 320);
    CHECK(pcm_pkt_decode(buf, (size_t)n, &q) == 0);
    CHECK(q.type == PCM_DATA && q.seq == 7 && q.n_bytes == 320);
    CHECK(memcmp(q.data, p.data, 320) == 0);
}

static void test_end(void)
{
    pcm_pkt_t p = {0}, q;
    uint8_t buf[PCM_MAX_PKT];
    p.type = PCM_END;
    p.seq = 99;
    int n = pcm_pkt_encode(&p, buf, sizeof buf);
    CHECK(n == PCM_HDR);
    CHECK(pcm_pkt_decode(buf, (size_t)n, &q) == 0);
    CHECK(q.type == PCM_END && q.seq == 99);
}

static void test_bad(void)
{
    pcm_pkt_t p = {0}, q;
    uint8_t buf[PCM_MAX_PKT];

    /* payload over the limit is refused by the encoder */
    p.type = PCM_DATA;
    p.n_bytes = PCM_MAX_PAYLOAD + 1;
    CHECK(pcm_pkt_encode(&p, buf, sizeof buf) == -1);

    /* short buffer, bad magic, truncated DATA */
    p.type = PCM_START;
    CHECK(pcm_pkt_encode(&p, buf, PCM_HDR - 1) == -1);
    uint8_t good[PCM_HDR] = {'V', 'A', 1, PCM_START};
    CHECK(pcm_pkt_decode(good, PCM_HDR, &q) == 0);
    good[1] = 'X';
    CHECK(pcm_pkt_decode(good, PCM_HDR, &q) == -1);

    uint8_t d[PCM_HDR + 4] = {'V', 'A', 1, PCM_DATA};
    d[14] = 8; /* claims 8 bytes but only 4 present */
    CHECK(pcm_pkt_decode(d, sizeof d, &q) == -1);
}

int main(void)
{
    int before = failures;
    test_start();
    printf("%s start\n", failures == before ? "ok  " : "FAIL");
    before = failures;
    test_data();
    printf("%s data\n", failures == before ? "ok  " : "FAIL");
    before = failures;
    test_end();
    printf("%s end\n", failures == before ? "ok  " : "FAIL");
    before = failures;
    test_bad();
    printf("%s bad input\n", failures == before ? "ok  " : "FAIL");
    printf("4 tests, %d failed checks\n", failures);
    return failures != 0;
}
