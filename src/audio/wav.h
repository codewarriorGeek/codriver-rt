/*
 * Minimal WAV reader for the pre-rendered cab audio: 16-bit PCM, mono.
 * Little-endian hosts only (x86_64 and aarch64 QNX targets are).
 */
#ifndef WAV_H
#define WAV_H

#include <stddef.h>
#include <stdint.h>

/* Parses a WAV held in memory. On success returns 0 and points *pcm into
 * buf (not copied), with *n samples. Returns -1 for anything that is not
 * 16-bit mono PCM with a complete data chunk. */
int wav_parse(const uint8_t *buf, size_t len, const int16_t **pcm, size_t *n, uint32_t *rate);

/* Reads a WAV file into a new malloc'd sample buffer (*pcm, free it).
 * Returns 0, or -1 on any error. */
int wav_load(const char *path, int16_t **pcm, size_t *n, uint32_t *rate);

#endif
