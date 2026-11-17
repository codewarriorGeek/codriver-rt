#include "wake.h"

#include <string.h>

#define MAX_TOK 6
#define TOK_LEN 16

typedef struct {
    char w[TOK_LEN]; /* lower case, letters and digits only */
    size_t end;      /* offset in the text just past this token */
} tok_t;

static int is_alnum(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

/* Splits the first MAX_TOK words of text. Apostrophes are dropped inside a
 * word; every other non-alphanumeric character separates words, so
 * "Co-Driver" gives "co" "driver". */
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

static int is_greeting(const char *w)
{
    return !strcmp(w, "hey") || !strcmp(w, "hi") || !strcmp(w, "ok") || !strcmp(w, "okay");
}

/* How Parakeet spells "Loomy" (measured on QNX, see wake.h). */
static const char *const NAMES[] = {"loomy", "lumi", "loumi", "loomie", "lumie", "loomi"};

/* Length in tokens of the wake name starting at t[i], or 0. */
static int wake_at(const tok_t *t, int n, int i)
{
    if (i >= n)
        return 0;
    for (size_t k = 0; k < sizeof NAMES / sizeof NAMES[0]; k++)
        if (!strcmp(t[i].w, NAMES[k]))
            return 1;
    return 0;
}

int wake_match(const char *text, size_t *cmd)
{
    tok_t t[MAX_TOK];
    int n = tokenize(text, t);
    if (n < 2 || !is_greeting(t[0].w)) /* the greeting is required */
        return 0;
    int i = 1;
    int k = wake_at(t, n, i);
    if (!k)
        return 0;

    size_t off = t[i + k - 1].end, len = strlen(text);
    while (off < len && !is_alnum(text[off]))
        off++;
    *cmd = off;
    return 1;
}
