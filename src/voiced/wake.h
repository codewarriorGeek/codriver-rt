/*
 * Wake word on the transcript: the driver calls "Loomy" the way you call a
 * person, anywhere in the sentence:
 *
 *   "Loomy, where can I park tonight?"
 *   "Where can I park tonight, Loomy?"
 *   "Man, this traffic. Loomy, how long until my break?"
 *   "Hey Loomy, ..."  (a greeting or filler word in front still works)
 *
 * The match is made on Parakeet's text rather than with a separate keyword
 * model. "Loomy" is not a dictionary word, so the accepted spellings are the
 * ones Parakeet produced for it on QNX (docs/evidence/G3-voiced/).
 *
 * Calling is told apart from mentioning by how the name sits in the
 * sentence. Speakers set a called name off with a pause, which Parakeet
 * writes as punctuation. The name counts as a call when it:
 *   - starts the utterance or a clause (after , . ! ? ; :) and is not
 *     followed by a verb that makes it the subject ("Loomy is ...");
 *   - ends the utterance after a comma or other punctuation ("..., Loomy?");
 *   - follows a greeting or filler word that starts a clause ("Hey Loomy",
 *     "Okay so Loomy").
 * "I asked Loomy earlier", "tell Loomy hello" and "Loomy is smart" do not
 * match.
 *
 * Pure C11, no OS calls; tested on the host.
 */
#ifndef WAKE_H
#define WAKE_H

#include <stddef.h>

/* Returns 1 if the driver called Loomy in text, else 0. On a match the
 * request is copied into req (NUL-terminated, at most req_sz - 1 bytes):
 * the words after the name, or, when the name ends the sentence, the words
 * before it with the closing punctuation kept ("Where is it, Loomy?" gives
 * "Where is it?"). An empty req means the driver said only the name.
 * req_sz of strlen(text) + 1 is always enough. */
int wake_match(const char *text, char *req, size_t req_sz);

/* Returns 1 if text says the name at all. After a bare "Loomy", a sentence
 * that mentions the name without calling it ("Loomy is pretty smart") is
 * talk about Loomy, not the follow-up request. */
int wake_mentions(const char *text);

#endif
