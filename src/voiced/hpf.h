/* High-pass filter for the cab microphone: 4th-order Butterworth, two
 * biquad sections. Truck and bus cab noise has almost all its power below
 * 300 Hz (engine and road rumble, docs/G11-cab-noise.md); removing it before
 * voice activity detection and recognition keeps the voice and drops most
 * of the noise. */
#ifndef CODRIVER_HPF_H
#define CODRIVER_HPF_H

typedef struct {
    float b0, b1, b2, a1, a2;
    float x1, x2, y1, y2;
} biquad_t;

typedef struct {
    biquad_t s[2];
    int on;
} hpf_t;

/* cutoff_hz <= 0 turns the filter off (samples pass unchanged). */
void hpf_init(hpf_t *h, float cutoff_hz, float rate_hz);
void hpf_reset(hpf_t *h);
float hpf_run(hpf_t *h, float x);

#endif
