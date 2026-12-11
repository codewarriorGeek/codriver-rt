#include "resample.h"

size_t resample_len(size_t n, int in_rate, int out_rate)
{
    if (n == 0 || in_rate <= 0 || out_rate <= 0)
        return 0;
    return (size_t)(((unsigned long long)n * (unsigned)out_rate + (unsigned)in_rate - 1) / (unsigned)in_rate);
}

static float at(const float *x, size_t n, long i)
{
    if (i < 0)
        return x[0];
    if ((size_t)i >= n)
        return x[n - 1];
    return x[i];
}

void resample(const float *in, size_t n, int in_rate, float *out, int out_rate)
{
    size_t m = resample_len(n, in_rate, out_rate);
    for (size_t k = 0; k < m; k++) {
        /* position in the input, exact as a fraction */
        unsigned long long num = (unsigned long long)k * (unsigned)in_rate;
        long i = (long)(num / (unsigned)out_rate);
        float t = (float)(num % (unsigned)out_rate) / (float)out_rate;
        float p0 = at(in, n, i - 1), p1 = at(in, n, i), p2 = at(in, n, i + 1), p3 = at(in, n, i + 2);
        out[k] = p1 + 0.5f * t * (p2 - p0 + t * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + t * (3.0f * (p1 - p2) + p3 - p0)));
    }
}
