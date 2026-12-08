#include "wake.h"

#include <string.h>

#define MAX_TOK 96 /* 15 s of speech is about 50 words */
#define TOK_LEN 16

typedef struct {
    char w[TOK_LEN]; /* lower case, letters and digits only */
    size_t start;    /* offset of the first character */
    size_t end;      /* offset just past the token */
} tok_t;

static int is_alnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

static int is_punct(char c)
{
    return c == ',' || c == '.' || c == '!' || c == '?' || c == ';' || c == ':';
}

/* Splits text into words. Apostrophes are dropped inside a word ("Lumi's"
 * gives "lumis", which is not the name); every other non-alphanumeric
 * character separates words, so "Co-Driver" gives "co" "driver". */
static int tokenize(const char *text, tok_t *t)
{
    int n = 0;
    size_t i = 0, len = strlen(text);
    while (i < len && n < MAX_TOK) {
        while (i < len && !is_alnum(text[i]))
            i++;
        if (i >= len)
            break;
        size_t k = 0;
        t[n].start = i;
        while (i < len && (is_alnum(text[i]) || text[i] == '\'')) {
            if (text[i] != '\'' && k < TOK_LEN - 1)
                t[n].w[k++] = lower(text[i]);
            i++;
        }
        t[n].w[k] = '\0';
        t[n].end = i;
        n++;
    }
    return n;
}

static int in_list(const char *w, const char *const *list)
{
    for (; *list; list++)
        if (!strcmp(w, *list))
            return 1;
    return 0;
}

/* How Parakeet spells "Loomy" (measured on QNX, see wake.h). */
static const char *const NAMES[] = {"loomy", "lumi", "loumi", "loomie", "lumie", "loomi",
                                     "looney", "loony", "luna", NULL};

/* Spellings heard only in cab noise (docs/G11-cab-noise.md). They are also
 * ordinary words ("Looney Tunes"), so they count only when set off by
 * punctuation right after: "Looney, where ...", "..., Luna?". */
static const char *const NOISY_NAMES[] = {"looney", "loony", "luna", NULL};

/* Words that may come straight before a called name. */
static const char *const CALLERS[] = {"hey", "hi", "ok", "okay", "so", "well", "oh", "now",
                                      "um", "uh", "alright", "yo", NULL};

/* Words that, right after the name, make it the subject of a sentence about
 * Loomy rather than a call to it. */
static const char *const SUBJECT_VERBS[] = {
    "is", "was", "isnt", "wasnt", "has", "had", "hasnt", "said", "says", "told", "thinks",
    "knows", "does", "did", "doesnt", "didnt", "and", "or", "will", "would", "wont", "might",
    "keeps", "got", "gets", "seems", "sounds", "never", "always", NULL};

/* Words that, right before a name ending a question, make the name an object
 * ("Have you met Loomy?", "¿Conoces a Lumi?") rather than a call. English and
 * Spanish. */
static const char *const OBJECT_WORDS[] = {
    "to", "with", "about", "for", "from", "at", "of", "by", "on", "is", "was", "that", "this",
    "the", "a", "an", "my", "your", "our", "his", "her", "their", "met", "meet", "ask", "asked",
    "call", "called", "tell", "told", "see", "seen", "saw", "like", "love", "hear", "heard",
    "named", "trust", "use", "using", "made", "make", "built", "build", "created", "know",
    "knows", "fix", "fixed", "update", "updated", "de", "con", "para", "por", "sobre", "es", "el", "la",
    "al", "mi", "tu", "su", NULL};

/* 1 if punctuation sits between the end of token a and position b. */
static int punct_between(const char *text, size_t a, size_t b)
{
    for (size_t i = a; i < b; i++)
        if (is_punct(text[i]))
            return 1;
    return 0;
}

static int punct_before(const char *text, const tok_t *t, int i)
{
    return i == 0 || punct_between(text, t[i - 1].end, t[i].start);
}

static int punct_after(const char *text, const tok_t *t, int n, int i)
{
    return punct_between(text, t[i].end, i + 1 < n ? t[i + 1].start : strlen(text));
}

/* If token i is the name used as a call, returns the index of the first
 * token of the call ("hey" in "hey Loomy"), else -1. */
static int called_at(const char *text, const tok_t *t, int n, int i)
{
    if (!in_list(t[i].w, NAMES))
        return -1;
    int last = (i == n - 1);
    if (in_list(t[i].w, NOISY_NAMES) && !punct_after(text, t, n, i))
        return -1;
    int after_ok = last || punct_after(text, t, n, i) || !in_list(t[i + 1].w, SUBJECT_VERBS);

    /* "Hey Loomy", "Hey, Loomy", "okay so Loomy": caller words that start a
     * clause belong to the call */
    int j = i;
    while (j > 0 && in_list(t[j - 1].w, CALLERS))
        j--;
    if (j < i && punct_before(text, t, j) && after_ok)
        return j;

    if (punct_before(text, t, i) && after_ok)
        return i;

    /* "What speed am I going Loomy?": the recogniser often drops the comma
     * before a name that ends a question. Accept it there, unless the word
     * before takes the name as its object. Statements ending in the name
     * ("... named her doll Loomy.") stay a mention. */
    if (last && i >= 2 && !in_list(t[i - 1].w, OBJECT_WORDS)) {
        size_t k = t[i].end, len = strlen(text);
        while (k < len && (text[k] == ' ' || text[k] == '\t'))
            k++;
        if (k < len && text[k] == '?')
            return i;
    }
    return -1;
}

static void copy_out(char *req, size_t req_sz, const char *s, size_t n)
{
    if (n > req_sz - 1)
        n = req_sz - 1;
    memcpy(req, s, n);
    req[n] = '\0';
}

int wake_match(const char *text, char *req, size_t req_sz)
{
    if (!req || req_sz == 0)
        return 0;
    req[0] = '\0';
    tok_t t[MAX_TOK];
    int n = tokenize(text, t);
    for (int i = 0; i < n; i++) {
        int first = called_at(text, t, n, i);
        if (first < 0)
            continue;

        /* the request after the name ... */
        size_t len = strlen(text), a = t[i].end;
        while (a < len && !is_alnum(text[a]))
            a++;
        if (a < len) {
            copy_out(req, req_sz, text + a, len - a);
            return 1;
        }
        /* ... or, with the name last after a comma, the words before it in
         * the same sentence. After a full stop the name stands alone. */
        size_t b = t[first].start;
        int sentence_end = 0;
        while (b > 0 && !is_alnum(text[b - 1])) {
            char c = text[b - 1];
            sentence_end |= (c == '.' || c == '!' || c == '?');
            b--;
        }
        size_t s = b;
        while (s > 0 && text[s - 1] != '.' && text[s - 1] != '!' && text[s - 1] != '?')
            s--;
        while (s < b && !is_alnum(text[s]))
            s++;
        if (b > s && !sentence_end) {
            char close = 0; /* keep "?" or "." from after the name */
            for (size_t k = t[i].end; k < len; k++)
                if (text[k] == '?' || text[k] == '.' || text[k] == '!') {
                    close = text[k];
                    break;
                }
            copy_out(req, req_sz, text + s, b - s);
            size_t m = strlen(req);
            if (close && m + 1 < req_sz) {
                req[m] = close;
                req[m + 1] = '\0';
            }
        }
        return 1;
    }
    return 0;
}

int wake_mentions(const char *text)
{
    tok_t t[MAX_TOK];
    int n = tokenize(text, t);
    for (int i = 0; i < n; i++)
        if (in_list(t[i].w, NAMES))
            return 1;
    return 0;
}
