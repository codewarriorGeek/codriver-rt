/*
 * Wake word on the transcript: "Hey Loomy" (or "Hi", "OK", "Okay" Loomy)
 * at the start of an utterance.
 *
 * The match is made on Parakeet's text rather than with a separate keyword
 * model. "Loomy" is not a dictionary word, so the accepted spellings are the
 * ones Parakeet produced for it on QNX across four voices, clean and with
 * road noise: Lumi, Loomy, Loumi, Loomie (docs/evidence/G3-voiced/
 * wake_loomy.txt), plus Lumie and Loomi. A short name wakes by accident more
 * easily, so the greeting is required, and the name must come first:
 * "Hey Louie", "the cab is roomy" or "hey, look at me" never match.
 *
 * Pure C11, no OS calls; tested on the host.
 */
#ifndef WAKE_H
#define WAKE_H

#include <stddef.h>

/* Returns 1 if text starts with the wake phrase, else 0. On a match, *cmd is
 * set to the offset in text where the request after the wake phrase begins
 * (leading spaces and punctuation skipped); *cmd == strlen(text) means the
 * driver said only the wake phrase. */
int wake_match(const char *text, size_t *cmd);

#endif
