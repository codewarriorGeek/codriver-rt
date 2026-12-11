/* Sample-rate conversion for the Spanish voice: Piper speaks at 22,050 Hz,
 * cabaudio plays 24,000 Hz. Cubic (Catmull-Rom) interpolation; upsampling by
 * 8.8%, so no anti-alias filter is needed. */
#ifndef CODRIVER_RESAMPLE_H
#define CODRIVER_RESAMPLE_H

#include <stddef.h>

/* Number of output samples for n input samples. */
size_t resample_len(size_t n, int in_rate, int out_rate);

/* Writes resample_len(n, ...) samples to out. */
void resample(const float *in, size_t n, int in_rate, float *out, int out_rate);

#endif
