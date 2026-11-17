/*
 * Utterance endpointing from per-frame speech probabilities (Silero VAD,
 * one probability per 512-sample frame, 32 ms at 16 kHz).
 *
 * Speech starts after start_frames consecutive frames at or above p_on.
 * It ends after hang_frames consecutive frames below p_off (hysteresis:
 * p_off < p_on, so a breath or a short pause does not cut the sentence),
 * or when the utterance reaches max_frames. Utterances with fewer than
 * min_speech frames of speech are dropped as clicks or bumps.
 *
 * The utterance spans [begin, end) in frame numbers: begin includes up to
 * preroll frames before the first speech frame, so the first syllable is
 * not clipped; end keeps tail frames after the last speech frame.
 *
 * Pure C11, no OS calls; tested on the host with synthetic probabilities.
 */
#ifndef ENDPOINT_H
#define ENDPOINT_H

typedef struct {
    float p_on, p_off;
    int start_frames, hang_frames, max_frames, min_speech, preroll, tail;
} ep_params_t;

typedef enum { EP_NONE = 0, EP_START, EP_END, EP_DROP } ep_event_t;

typedef struct {
    ep_params_t p;
    long frame;        /* frames pushed so far */
    int active;        /* inside an utterance */
    int on_run;        /* consecutive frames >= p_on */
    int off_run;       /* consecutive frames < p_off while active */
    long first_speech; /* first speech frame of the utterance */
    long last_speech;  /* last frame >= p_off of the utterance */
    int speech_frames; /* frames >= p_off inside the utterance */
    long begin, end;   /* utterance bounds, valid after EP_START / EP_END */
} ep_t;

/* Defaults for the cab: 96 ms to start, 608 ms of silence to end, 15 s max. */
ep_params_t ep_default_params(void);
void ep_init(ep_t *ep, ep_params_t p);

/* Feeds one frame's speech probability. EP_START sets begin; EP_END sets
 * begin and end; EP_DROP means the utterance was too short. */
ep_event_t ep_push(ep_t *ep, float prob);

/* Ends an open utterance at end of stream; returns EP_END, EP_DROP or
 * EP_NONE. */
ep_event_t ep_flush(ep_t *ep);

#endif
