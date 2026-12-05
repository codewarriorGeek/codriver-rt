#include "arbiter.h"

#include <stdlib.h>
#include <string.h>

const char *cab_level_name(int level)
{
    switch (level) {
    case CAB_SAFETY: return "SAFETY";
    case CAB_COMPLIANCE: return "COMPLIANCE";
    case CAB_ASSIST: return "ASSIST";
    default: return "idle";
    }
}

void arb_init(cab_arb_t *a)
{
    memset(a, 0, sizeof *a);
    a->playing = -1;
}

static void seg_free(cab_seg_t *s)
{
    if (s->owned)
        free((void *)s->pcm);
    free(s);
}

static void pop(cab_arb_t *a, int l)
{
    cab_seg_t *s = a->head[l];
    a->head[l] = s->next;
    if (!a->head[l])
        a->tail[l] = NULL;
    a->queued[l]--;
    seg_free(s);
}

int arb_flush(cab_arb_t *a, cab_level_t level)
{
    int n = 0;
    while (a->head[level]) {
        pop(a, level);
        n++;
    }
    if (a->playing == (int)level)
        a->playing = -1;
    return n;
}

void arb_free(cab_arb_t *a)
{
    for (int l = 0; l < CAB_NLEVELS; l++)
        arb_flush(a, (cab_level_t)l);
}

int arb_push(cab_arb_t *a, cab_level_t level, const int16_t *pcm, size_t n, int owned,
             uint64_t t_event_ns, const char *name)
{
    if ((int)level < 0 || level >= CAB_NLEVELS || !pcm || n == 0) {
        if (owned)
            free((void *)pcm);
        return -1;
    }
    cab_seg_t *s = calloc(1, sizeof *s);
    if (!s) {
        if (owned)
            free((void *)pcm);
        return -1;
    }
    s->pcm = pcm;
    s->n = n;
    s->owned = owned;
    s->t_event_ns = t_event_ns;
    if (name) {
        strncpy(s->name, name, sizeof s->name - 1);
    }
    /* the newest safety alert replaces one still queued or playing */
    if (level == CAB_SAFETY && a->head[CAB_SAFETY]) {
        arb_flush(a, CAB_SAFETY);
        a->safety_replaced++;
    }
    /* no assistant speech while a safety alert is queued or playing: it would
     * only start after the alert, while the driver is still busy */
    if (level == CAB_ASSIST && (a->head[CAB_SAFETY] || a->playing == CAB_SAFETY)) {
        seg_free(s);
        a->assist_cut++;
        return -2;
    }
    if (a->tail[level])
        a->tail[level]->next = s;
    else
        a->head[level] = s;
    a->tail[level] = s;
    a->queued[level]++;
    return a->playing >= 0 && (int)level > a->playing;
}

static int top(const cab_arb_t *a)
{
    for (int l = CAB_NLEVELS - 1; l >= 0; l--)
        if (a->head[l])
            return l;
    return -1;
}

void arb_next(cab_arb_t *a, int16_t *out, size_t n, cab_chunk_t *info)
{
    memset(info, 0, sizeof *info);
    info->level = -1;
    info->cut_level = -1;

    /* preemption: a higher level is waiting while a lower one is mid-segment */
    int t = top(a);
    if (a->playing >= 0 && t > a->playing) {
        int p = a->playing;
        info->cut_level = p;
        a->preempts++;
        if (p == CAB_ASSIST) {
            a->assist_cut += (uint32_t)arb_flush(a, CAB_ASSIST);
        } else if (a->head[p]) {
            a->head[p]->pos = 0; /* replay the warning after the alert */
        }
        a->playing = -1;
    }

    size_t f = 0;
    while (f < n) {
        int l = top(a);
        if (l < 0) {
            a->playing = -1;
            break;
        }
        if (info->level >= 0 && l != info->level)
            break; /* one level per chunk: the next level starts on the next chunk */
        cab_seg_t *s = a->head[l];
        /* a safety alert starts: drop assistant speech waiting behind it */
        if (l == CAB_SAFETY && s->pos == 0 && a->head[CAB_ASSIST]) {
            a->assist_cut += (uint32_t)arb_flush(a, CAB_ASSIST) ? 1 : 0;
            if (info->cut_level < 0)
                info->cut_level = CAB_ASSIST;
        }
        if (s->pos == 0 && !info->seg_start) {
            info->seg_start = 1;
            info->t_event_ns = s->t_event_ns;
            memcpy(info->name, s->name, sizeof info->name);
        }
        size_t k = s->n - s->pos;
        if (k > n - f)
            k = n - f;
        memcpy(out + f, s->pcm + s->pos, k * sizeof *out);
        s->pos += k;
        f += k;
        info->level = l;
        a->playing = l;
        if (s->pos == s->n) {
            pop(a, l);
            if (!a->head[l])
                a->playing = -1;
        }
    }
    info->audio = f;
    if (f < n)
        memset(out + f, 0, (n - f) * sizeof *out);
}
