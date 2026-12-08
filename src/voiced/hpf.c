#include "hpf.h"

#include <math.h>

/* Audio EQ Cookbook (R. Bristow-Johnson) high-pass section. */
static void section(biquad_t *b, float fc, float fs, float q)
{
    const double w = 2.0 * 3.14159265358979323846 * fc / fs, c = cos(w), al = sin(w) / (2.0 * q);
    const double a0 = 1.0 + al;
    b->b0 = (float)((1.0 + c) / 2.0 / a0);
    b->b1 = (float)(-(1.0 + c) / a0);
    b->b2 = b->b0;
    b->a1 = (float)(-2.0 * c / a0);
    b->a2 = (float)((1.0 - al) / a0);
    b->x1 = b->x2 = b->y1 = b->y2 = 0.0f;
}

void hpf_init(hpf_t *h, float cutoff_hz, float rate_hz)
{
    h->on = cutoff_hz > 0.0f && cutoff_hz < rate_hz / 2.0f;
    if (!h->on)
        return;
    /* Butterworth 4th order = sections with Q 0.5412 and 1.3066 */
    section(&h->s[0], cutoff_hz, rate_hz, 0.54119610f);
    section(&h->s[1], cutoff_hz, rate_hz, 1.30656296f);
}

void hpf_reset(hpf_t *h)
{
    for (int i = 0; i < 2; i++)
        h->s[i].x1 = h->s[i].x2 = h->s[i].y1 = h->s[i].y2 = 0.0f;
}

static float step(biquad_t *b, float x)
{
    const float y = b->b0 * x + b->b1 * b->x1 + b->b2 * b->x2 - b->a1 * b->y1 - b->a2 * b->y2;
    b->x2 = b->x1;
    b->x1 = x;
    b->y2 = b->y1;
    b->y1 = y;
    return y;
}

float hpf_run(hpf_t *h, float x)
{
    if (!h->on)
        return x;
    return step(&h->s[1], step(&h->s[0], x));
}
