/*
 * Wake word on the transcript: "Co-Driver", "CoDriver" or "co driver",
 * optionally after "hey", "hi", "ok" or "okay", at the start of an utterance.
 *
 * The match is made on Parakeet's text rather than with a separate keyword
 * model: in the G1 tests Parakeet spelled "Co-Driver" exactly on every clip,
 * clean and noisy. Requiring the wake word at the start keeps ordinary cab
 * talk that merely mentions a driver ("the driver ahead is slow") from
 * waking the assistant.
 *
 * Pure C11, no OS calls; tested on the host.
 */
#ifndef WAKE_H
#define WAKE_H

#include <stddef.h>

/* Returns 1 if text starts with the wake word, else 0. On a match, *cmd is
 * set to the offset in text where the request after the wake word begins
 * (leading spaces and punctuation skipped); *cmd == strlen(text) means the
 * driver said only the wake word. */
int wake_match(const char *text, size_t *cmd);

#endif
