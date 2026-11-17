#include "endpoint.h"

ep_params_t ep_default_params(void)
{
    ep_params_t p;
    p.p_on = 0.5f;
    p.p_off = 0.35f;
    p.start_frames = 3;  /* 96 ms */
    p.hang_frames = 19;  /* 608 ms */
    p.max_frames = 469;  /* 15 s */
    p.min_speech = 8;    /* 256 ms */
    p.preroll = 10;      /* 320 ms */
    p.tail = 6;          /* 192 ms */
    return p;
}

void ep_init(ep_t *ep, ep_params_t p)
{
    ep->p = p;
    ep->frame = 0;
    ep->active = 0;
    ep->on_run = 0;
    ep->off_run = 0;
    ep->first_speech = ep->last_speech = 0;
    ep->speech_frames = 0;
    ep->begin = ep->end = 0;
}

static ep_event_t finish(ep_t *ep)
{
    ep->active = 0;
    ep->on_run = 0;
    ep->off_run = 0;
    ep->end = ep->last_speech + 1 + ep->p.tail;
    if (ep->end > ep->frame)
        ep->end = ep->frame;
    return ep->speech_frames >= ep->p.min_speech ? EP_END : EP_DROP;
}

ep_event_t ep_push(ep_t *ep, float prob)
{
    long f = ep->frame++;

    if (!ep->active) {
        ep->on_run = prob >= ep->p.p_on ? ep->on_run + 1 : 0;
        if (ep->on_run < ep->p.start_frames)
            return EP_NONE;
        ep->active = 1;
        ep->off_run = 0;
        ep->first_speech = f - (ep->p.start_frames - 1);
        ep->last_speech = f;
        ep->speech_frames = ep->p.start_frames;
        ep->begin = ep->first_speech - ep->p.preroll;
        if (ep->begin < 0)
            ep->begin = 0;
        return EP_START;
    }

    if (prob >= ep->p.p_off) {
        ep->off_run = 0;
        ep->last_speech = f;
        ep->speech_frames++;
    } else {
        ep->off_run++;
    }

    if (ep->off_run >= ep->p.hang_frames || ep->frame - ep->begin >= ep->p.max_frames)
        return finish(ep);
    return EP_NONE;
}

ep_event_t ep_flush(ep_t *ep)
{
    if (!ep->active)
        return EP_NONE;
    return finish(ep);
}
