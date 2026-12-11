/*
 * Spanish text to phonemes for the Piper voice es_MX-ald-medium, on the target.
 *
 * sherpa-onnx 2.0 no longer bundles espeak-ng, so a Piper voice needs its
 * phonemes from outside. Spanish spelling is regular enough for rules: this
 * module writes the same IPA that espeak-ng's "es-419" voice (the one the
 * model was trained with) writes for the sentences CoDriver speaks: seseo,
 * yeismo, b/d/g softened between sounds, n assimilated before b, p, m and g,
 * stress by the written accent or the usual Spanish rule, function words
 * unstressed. Checked word by word against espeak-ng on the host
 * (tests/test_es_g2p.c, tools/spanish/check_g2p.py).
 *
 * Numbers become words first: "2 horas y 30 minutos", "58%", "1,060",
 * "2,5" are spoken as Spanish words, with "una" before feminine nouns.
 */
#ifndef CODRIVER_ES_G2P_H
#define CODRIVER_ES_G2P_H

#include <stddef.h>
#include <stdint.h>

/* Rewrites numbers, "%" and a few unit abbreviations in UTF-8 text as Spanish
 * words. Returns the length written (always NUL-terminated, truncated to fit). */
size_t es_normalize(const char *in, char *out, size_t out_sz);

/* Spanish UTF-8 text (already normalised) to Piper phoneme codepoints, one
 * sentence after another; sent_lens[k] is the number of codepoints of
 * sentence k. Returns the total number of codepoints (at most max_cps), and
 * sets *n_sent (at most max_sent). Text is normalised internally too, so
 * digits may be passed directly. */
int es_phonemize(const char *text, int32_t *cps, int max_cps, int32_t *sent_lens, int max_sent, int *n_sent);

#endif
