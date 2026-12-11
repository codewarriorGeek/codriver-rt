#include "es_g2p.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- numbers to words ----------------------------------------------------- */

static const char *const SMALL[30] = {
    "cero", "uno", "dos", "tres", "cuatro", "cinco", "seis", "siete", "ocho", "nueve",
    "diez", "once", "doce", "trece", "catorce", "quince", "dieciséis", "diecisiete", "dieciocho",
    "diecinueve", "veinte", "veintiuno", "veintidós", "veintitrés", "veinticuatro", "veinticinco",
    "veintiséis", "veintisiete", "veintiocho", "veintinueve"};
static const char *const TENS[10] = {"", "", "", "treinta", "cuarenta", "cincuenta",
                                     "sesenta", "setenta", "ochenta", "noventa"};
static const char *const HUNDREDS[10] = {"", "ciento", "doscient", "trescient", "cuatrocient",
                                         "quinient", "seiscient", "setecient", "ochocient",
                                         "novecient"};

/* gender of what is counted: 0 nothing follows ("uno"), 1 a masculine noun
 * ("un minuto"), 2 a feminine noun ("una hora", "doscientas millas") */
typedef struct {
    char *p;
    size_t left;
} sbuf_t;

static void put(sbuf_t *b, const char *s)
{
    size_t n = strlen(s);
    if (n >= b->left)
        n = b->left ? b->left - 1 : 0;
    memcpy(b->p, s, n);
    b->p += n;
    b->left -= n;
    if (b->left)
        *b->p = '\0';
}

static void one(sbuf_t *b, int r, int g)
{
    if (r == 1)
        put(b, g == 0 ? "uno" : g == 1 ? "un" : "una");
    else if (r == 21)
        put(b, g == 0 ? "veintiuno" : g == 1 ? "veintiún" : "veintiuna");
    else
        put(b, SMALL[r]);
}

static void below_1000(sbuf_t *b, int n, int g)
{
    int h = n / 100, r = n % 100;
    if (h) {
        if (n == 100) {
            put(b, "cien");
            return;
        }
        put(b, HUNDREDS[h]);
        if (h > 1)
            put(b, g == 2 ? "as" : "os");
        if (r)
            put(b, " ");
    }
    if (!r)
        return;
    if (r < 30) {
        one(b, r, g);
    } else {
        put(b, TENS[r / 10]);
        if (r % 10) {
            put(b, " y ");
            one(b, r % 10, g);
        }
    }
}

static void number_words(sbuf_t *b, unsigned long long n, int g)
{
    if (n == 0) {
        put(b, "cero");
        return;
    }
    int mill = (int)(n / 1000000ULL % 1000ULL), th = (int)(n / 1000ULL % 1000ULL), rest = (int)(n % 1000ULL);
    int first = 1;
    if (mill) {
        if (mill == 1)
            put(b, "un millón");
        else {
            below_1000(b, mill, 1);
            put(b, " millones");
        }
        first = 0;
    }
    if (th) {
        if (!first)
            put(b, " ");
        if (th != 1) {
            below_1000(b, th, g == 2 ? 2 : 1);
            put(b, " ");
        }
        put(b, "mil");
        first = 0;
    }
    if (rest) {
        if (!first)
            put(b, " ");
        below_1000(b, rest, g);
    }
}

static int is_digit(char c) { return c >= '0' && c <= '9'; }
static int is_alpha_byte(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 0x80; }

/* the next word after position i, lower case ASCII letters and UTF-8 bytes */
static void next_word(const char *s, size_t i, char *w, size_t wsz)
{
    while (s[i] == ' ')
        i++;
    size_t k = 0;
    while (s[i] && is_alpha_byte((unsigned char)s[i]) && k + 1 < wsz) {
        char c = s[i++];
        w[k++] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    w[k] = '\0';
}

static int ieq_prefix(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z')
            x = (char)(x - 'A' + 'a');
        if (x != y || !x)
            return 0;
    }
    return 1;
}

static int in_words(const char *w, const char *const *list)
{
    for (; *list; list++)
        if (!strcmp(w, *list))
            return 1;
    return 0;
}

static const char *const FEMININE[] = {"hora", "horas", "milla", "millas", "vez", "veces", "semana",
                                       "semanas", "parada", "paradas", "salida", "salidas", "plaza",
                                       "plazas", "persona", "personas", "libra", "libras", "rpm", NULL};
static const char *const NOT_NOUNS[] = {"y", "o", "por", "de", "del", "a", "al", "en", "con", "coma",
                                        "punto", "mil", "millones", "más", "menos", "que", "es", "son",
                                        "antes", "después", "hasta", "para", NULL};

/* whole-word abbreviations */
static const char *const ABBR[][2] = {{"mph", "millas por hora"}, {"km/h", "kilómetros por hora"},
                                      {"kph", "kilómetros por hora"}, {"rpm", "revoluciones por minuto"},
                                      {"km", "kilómetros"}, {NULL, NULL}};

size_t es_normalize(const char *in, char *out, size_t out_sz)
{
    sbuf_t b = {out, out_sz};
    if (out_sz)
        out[0] = '\0';
    size_t n = strlen(in), i = 0;
    while (i < n) {
        /* abbreviations, as whole words */
        if (is_alpha_byte((unsigned char)in[i]) && (i == 0 || !is_alpha_byte((unsigned char)in[i - 1]))) {
            int done = 0;
            for (int k = 0; ABBR[k][0]; k++) {
                size_t L = strlen(ABBR[k][0]);
                if (ieq_prefix(in + i, ABBR[k][0], L) && !is_alpha_byte((unsigned char)in[i + L])) {
                    put(&b, ABBR[k][1]);
                    i += L;
                    done = 1;
                    break;
                }
            }
            if (done)
                continue;
        }
        if (!is_digit(in[i])) {
            char c[2] = {in[i++], 0};
            put(&b, c);
            continue;
        }
        /* integer part, with English or Spanish thousands groups: 1,060 / 1.060 */
        unsigned long long v = 0;
        size_t j = i, ndig = 0;
        while (j < n && is_digit(in[j]) && ndig < 15) {
            v = v * 10 + (unsigned)(in[j++] - '0');
            ndig++;
        }
        while (ndig <= 3 && j + 3 < n + 1 && (in[j] == ',' || in[j] == '.') && is_digit(in[j + 1]) &&
               is_digit(in[j + 2]) && is_digit(in[j + 3]) && (j + 4 >= n || !is_digit(in[j + 4]))) {
            v = v * 1000 + (unsigned)((in[j + 1] - '0') * 100 + (in[j + 2] - '0') * 10 + (in[j + 3] - '0'));
            j += 4;
            ndig = 3; /* allow 1,234,567 */
        }
        /* decimal part: 2,5 / 2.5 */
        const char *dec = NULL;
        size_t dlen = 0;
        char sep = 0;
        if (j + 1 < n && (in[j] == ',' || in[j] == '.') && is_digit(in[j + 1])) {
            sep = in[j];
            dec = in + j + 1;
            while (j + 1 + dlen < n && is_digit(in[j + 1 + dlen]))
                dlen++;
            j += 1 + dlen;
        }
        /* what follows decides "uno" / "un" / "una" */
        size_t k = j;
        while (k < n && in[k] == ' ')
            k++;
        int pct = k < n && in[k] == '%';
        char w[32];
        next_word(in, pct ? k + 1 : j, w, sizeof w);
        int g = 0;
        if (!pct && !dec && w[0])
            g = in_words(w, FEMININE) ? 2 : in_words(w, NOT_NOUNS) ? 0 : 1;
        number_words(&b, v, g);
        if (dec) {
            put(&b, sep == ',' ? " coma " : " punto ");
            if (dec[0] == '0' || dlen > 3) {
                for (size_t d = 0; d < dlen; d++) {
                    put(&b, SMALL[dec[d] - '0']);
                    if (d + 1 < dlen)
                        put(&b, " ");
                }
            } else {
                unsigned long long dv = 0;
                for (size_t d = 0; d < dlen; d++)
                    dv = dv * 10 + (unsigned)(dec[d] - '0');
                number_words(&b, dv, 0);
            }
        }
        if (pct) {
            put(&b, " por ciento");
            j = k + 1;
        }
        i = j;
    }
    return (size_t)(b.p - out);
}

/* ---- letters to phonemes -------------------------------------------------- */

#define P_STRESS 0x02C8u  /* ˈ */
#define P_STRESS2 0x02CCu /* ˌ */
#define P_OPEN_E 0x025Bu  /* ɛ */
#define P_SMALL_I 0x026Au /* ɪ */
#define P_UPSILON 0x028Au /* ʊ */
#define P_BETA 0x03B2u
#define P_ETH 0x00F0u
#define P_G 0x0261u
#define P_GAMMA 0x0263u
#define P_ENG 0x014Bu
#define P_NY 0x0272u
#define P_JJ 0x029Du /* ʝ */
#define P_TAP 0x027Eu
#define P_ESH 0x0283u

/* sounds whose symbol depends on their neighbours */
enum { X_B = 0x110001, X_D, X_G, X_N, X_LL, X_Y };

typedef struct {
    uint32_t c;     /* phoneme, placeholder, or base vowel a e i o u */
    uint8_t vowel;  /* a vowel letter */
    uint8_t acc;    /* written accent */
    uint8_t glide;  /* 0 nucleus, 1 rising (j w), 2 falling (ɪ ʊ), 3 falling written j */
    uint8_t from_y; /* the vowel was written y */
} unit_t;

#define MAX_WORD 48
#define MAX_UNITS 64

static int vowel_of(uint32_t c, uint32_t *base, int *acc)
{
    *acc = 0;
    switch (c) {
    case 'a': case 'e': case 'i': case 'o': case 'u': *base = c; return 1;
    case 0xE1: *base = 'a'; *acc = 1; return 1;
    case 0xE9: *base = 'e'; *acc = 1; return 1;
    case 0xED: *base = 'i'; *acc = 1; return 1;
    case 0xF3: *base = 'o'; *acc = 1; return 1;
    case 0xFA: *base = 'u'; *acc = 1; return 1;
    case 0xFC: *base = 'u'; return 1; /* ü */
    case 0xE0: *base = 'a'; return 1;
    case 0xE8: *base = 'e'; return 1;
    case 0xEC: *base = 'i'; return 1;
    case 0xF2: *base = 'o'; return 1;
    case 0xF9: *base = 'u'; return 1;
    default: return 0;
    }
}

static int is_vowel_letter(uint32_t c)
{
    uint32_t b;
    int a;
    return vowel_of(c, &b, &a);
}

static int front(uint32_t c) { return c == 'e' || c == 'i' || c == 0xE9 || c == 0xED; }

static int push(unit_t *u, int n, uint32_t c)
{
    if (n < MAX_UNITS) {
        memset(&u[n], 0, sizeof u[n]);
        u[n].c = c;
        n++;
    }
    return n;
}

static int parse_word(const uint32_t *w, int n, unit_t *u)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        uint32_t c = w[i], nx = i + 1 < n ? w[i + 1] : 0, nx2 = i + 2 < n ? w[i + 2] : 0;
        uint32_t base;
        int acc;
        if (vowel_of(c, &base, &acc)) {
            m = push(u, m, base);
            if (m && u[m - 1].c == base) {
                u[m - 1].vowel = 1;
                u[m - 1].acc = (uint8_t)acc;
            }
            continue;
        }
        switch (c) {
        case 'y':
            if (nx && is_vowel_letter(nx)) {
                m = push(u, m, X_Y);
            } else {
                m = push(u, m, 'i');
                u[m - 1].vowel = 1;
                u[m - 1].from_y = 1;
            }
            break;
        case 'b': case 'v': m = push(u, m, X_B); break;
        case 'd': m = push(u, m, X_D); break;
        case 'f': case 'k': case 'm': case 'p': case 't': case 's': m = push(u, m, c); break;
        case 'z': m = push(u, m, 's'); break;
        case 'w': m = push(u, m, 'w'); break;
        case 'c':
            if (nx == 'h') {
                m = push(u, m, 't');
                m = push(u, m, P_ESH);
                i++;
            } else {
                m = push(u, m, front(nx) ? 's' : 'k');
            }
            break;
        case 'q':
            m = push(u, m, 'k');
            if (nx == 'u')
                i++;
            break;
        case 'g':
            if (front(nx)) {
                m = push(u, m, 'x');
            } else {
                m = push(u, m, X_G);
                if (nx == 'u' && front(nx2))
                    i++; /* gue, gui: the u is silent */
            }
            break;
        case 'j': m = push(u, m, 'x'); break;
        case 'h': break;
        case 0xF1: m = push(u, m, P_NY); break; /* ñ */
        case 'l':
            if (nx == 'l') {
                m = push(u, m, X_LL);
                i++;
            } else {
                m = push(u, m, 'l');
            }
            break;
        case 'r':
            if (nx == 'r') {
                m = push(u, m, 'r');
                i++;
            } else if (i == 0 || w[i - 1] == 'n' || w[i - 1] == 'l' || w[i - 1] == 's') {
                m = push(u, m, 'r');
            } else {
                m = push(u, m, P_TAP);
            }
            break;
        case 'x':
            m = push(u, m, 'k');
            m = push(u, m, 's');
            break;
        case 'n': m = push(u, m, X_N); break;
        default: break;
        }
    }
    return m;
}

static int weak(const unit_t *x) { return x->vowel && (x->c == 'i' || x->c == 'u') && !x->acc; }

/* marks glides; returns the number of syllable nuclei */
static int syllabify(unit_t *u, int m)
{
    for (int a = 0; a < m;) {
        if (!u[a].vowel) {
            a++;
            continue;
        }
        int b = a;
        while (b < m && u[b].vowel)
            b++;
        /* "muy": u, then a final y */
        if (b - a == 2 && weak(&u[a]) && u[a].c == 'u' && u[a + 1].from_y && b == m) {
            u[a + 1].glide = 3;
        } else {
            for (int j = a; j < b; j++) {
                if (!weak(&u[j]))
                    continue;
                if (j + 1 < b)
                    u[j].glide = 1;
                else if (j > a && u[j - 1].glide == 0)
                    u[j].glide = 2;
            }
        }
        a = b;
    }
    int nuc = 0;
    for (int i = 0; i < m; i++)
        nuc += u[i].vowel && u[i].glide == 0;
    return nuc;
}

/* Unstressed in running speech (as espeak-ng says them), and words spoken
 * with a lighter, secondary stress. */
static const char *const UNSTRESSED[] = {"el", "la", "los", "las", "lo", "le", "les", "de", "del", "a",
                                         "al", "en", "con", "por", "y", "e", "o", "u", "que", "se",
                                         "me", "te", "nos", "mi", "mis", "tu", "tus", "su", "sus",
                                         "sin", "si", NULL};
static const char *const LIGHT[] = {"para", "pero", "como", "cuando", "donde", "porque", "entre", NULL};

/* English place names CoDriver can say (the Ohio Turnpike's service plazas),
 * as a Spanish speaker says them; the letter rules would read "Great Lakes"
 * as "gre-at la-kes". */
static const char *const NAMES_IPA[][2] = {
    {"great", "ɡɾˈeɪt"}, {"lakes", "lˈeɪks"}, {"indian", "ˈindjan"}, {"meadow", "mˈeðoʊ"},
    {"tiffin", "tˈifin"}, {"river", "rˈiβeɾ"}, {"blue", "blˈu"}, {"heron", "xˈeɾon"},
    {"wyandot", "wˈaɪandot"}, {"erie", "ˈiɾi"}, {"islands", "ˈaɪlands"}, {"commodore", "kˈomoðoɾ"},
    {"perry", "pˈeri"}, {"middle", "mˈiðel"}, {"ridge", "rˈitʃ"}, {"vermilion", "beɾmˈiljon"},
    {"valley", "bˈali"}, {"towpath", "tˈaʊpas"}, {"portage", "pˈoɾtitʃ"}, {"bradys", "bɾˈeɪðis"},
    {"leap", "lˈip"}, {"mahoning", "maxˈonin"}, {"glacier", "ɡlˈeɪʃeɾ"}, {"hills", "xˈils"},
    {"ohio", "oxˈaɪo"}, {"turnpike", "tˈeɾnpaɪk"}, {NULL, NULL}};

typedef struct {
    uint32_t w[MAX_WORD];
    int n;
    int punct;    /* punctuation right after the word: , ; : . ! ? or 0 */
    int pause;    /* a pause (punctuation or start) before the word */
    int adverb;   /* the "mente" of an adverb: its e stays closed */
} word_t;

typedef struct {
    int32_t *cps;
    int max, n;
    uint32_t prev; /* last phoneme said, 0 after a pause */
    int prev_vowel;
} out_t;

static void emit(out_t *o, uint32_t c)
{
    if (o->n < o->max)
        o->cps[o->n++] = (int32_t)c;
    if (c != P_STRESS && c != P_STRESS2 && c != ' ') {
        o->prev = c;
        o->prev_vowel = c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' || c == P_OPEN_E ||
                        c == P_SMALL_I || c == P_UPSILON;
    }
}

static void to_utf8(const uint32_t *w, int n, char *s, size_t sz)
{
    size_t k = 0;
    for (int i = 0; i < n && k + 3 < sz; i++) {
        uint32_t c = w[i];
        if (c < 0x80) {
            s[k++] = (char)c;
        } else {
            s[k++] = (char)(0xC0 | (c >> 6));
            s[k++] = (char)(0x80 | (c & 0x3F));
        }
    }
    s[k] = '\0';
}

/* first sound of the next word, for n before b/p/m/g across words */
static uint32_t first_unit(const word_t *nw)
{
    if (!nw)
        return 0;
    unit_t u[MAX_UNITS];
    int m = parse_word(nw->w, nw->n, u);
    return m ? u[0].c : 0;
}

static void emit_utf8(out_t *o, const char *ipa)
{
    const unsigned char *p = (const unsigned char *)ipa;
    while (*p) {
        uint32_t c;
        if (*p < 0x80)
            c = *p++;
        else if ((*p & 0xE0) == 0xC0)
            c = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F), p += 2;
        else
            c = ((uint32_t)(*p & 0x0F) << 12) | ((uint32_t)(p[1] & 0x3F) << 6) | (p[2] & 0x3F), p += 3;
        emit(o, c);
    }
}

static void emit_word(out_t *o, const word_t *wd, const word_t *next)
{
    {
        char name[MAX_WORD * 3];
        to_utf8(wd->w, wd->n, name, sizeof name);
        for (int k = 0; NAMES_IPA[k][0]; k++)
            if (!strcmp(name, NAMES_IPA[k][0])) {
                emit_utf8(o, NAMES_IPA[k][1]);
                return;
            }
    }
    unit_t u[MAX_UNITS];
    int m = parse_word(wd->w, wd->n, u);
    int nuc = syllabify(u, m);
    char s[MAX_WORD * 3];
    to_utf8(wd->w, wd->n, s, sizeof s);

    /* which nucleus carries the stress */
    int stress = -1, acc_at = -1, k = 0;
    for (int i = 0; i < m; i++)
        if (u[i].vowel && u[i].glide == 0) {
            if (u[i].acc && acc_at < 0)
                acc_at = k;
            k++;
        }
    if (acc_at >= 0) {
        stress = acc_at;
    } else if (nuc > 0 && !in_words(s, UNSTRESSED)) {
        uint32_t last = wd->w[wd->n - 1];
        int paroxytone = (is_vowel_letter(last) || last == 'n' || last == 's');
        stress = (nuc >= 2 && paroxytone) ? nuc - 2 : nuc - 1;
    }
    uint32_t mark = in_words(s, LIGHT) ? P_STRESS2 : P_STRESS;
    /* lighter stress on every other syllable before it: ˌestasjˌonamjˈɛnto */
    int second_upto = (mark == P_STRESS) ? stress - 2 : -1;

    uint32_t after = (next && !wd->punct) ? first_unit(next) : 0;
    k = 0;
    for (int i = 0; i < m; i++) {
        uint32_t c = u[i].c, nx = i + 1 < m ? u[i + 1].c : after;
        if (u[i].vowel) {
            uint32_t v = c;
            if (u[i].glide == 1)
                v = c == 'i' ? 'j' : 'w';
            else if (u[i].glide == 2)
                v = c == 'i' ? P_SMALL_I : P_UPSILON;
            else if (u[i].glide == 3)
                v = 'j';
            if (u[i].glide == 0) {
                if (k == stress) {
                    emit(o, mark);
                    /* stressed e before n and a consonant is open: ciento, siguiente */
                    if (c == 'e' && mark == P_STRESS && !wd->adverb && i + 2 < m && u[i + 1].c == X_N && !u[i + 2].vowel)
                        v = P_OPEN_E;
                } else if (k <= second_upto && k % 2 == 0) {
                    emit(o, P_STRESS2);
                }
                k++;
            }
            emit(o, v);
            continue;
        }
        switch (c) {
        case X_B:
            emit(o, (o->prev == 0 || o->prev == 'm' || o->prev == 'n' || o->prev == P_ENG) ? 'b' : P_BETA);
            break;
        case X_D:
            /* after l only inside a word: caldo, but nivel de -> ð */
            emit(o, (o->prev == 0 || o->prev == 'n' || (o->prev == 'l' && i > 0) || i == m - 1) ? 'd' : P_ETH);
            break;
        case X_G:
            emit(o, (o->prev == 0 || o->prev == 'n' || o->prev == P_ENG) ? P_G : P_GAMMA);
            break;
        case X_N:
            emit(o, (nx == X_B || nx == 'p' || nx == 'f') ? 'm' : nx == X_G ? P_ENG : 'n');
            break;
        case X_LL:
            if (i > 0 && u[i - 1].vowel && i + 1 < m && u[i + 1].vowel) { /* calle, millas */
                emit(o, 'j');
                emit(o, 'j');
            } else {
                emit(o, P_JJ);
            }
            break;
        case X_Y:
            emit(o, P_JJ);
            break;
        default:
            emit(o, c);
        }
    }
}

static uint32_t lower_cp(uint32_t c)
{
    if (c >= 'A' && c <= 'Z')
        return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7)
        return c + 32;
    return c;
}

static int is_letter_cp(uint32_t c) { return (c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7); }

int es_phonemize(const char *text, int32_t *cps, int max_cps, int32_t *sent_lens, int max_sent, int *n_sent)
{
    *n_sent = 0;
    size_t tl = strlen(text), nsz = tl * 6 + 64;
    char *norm = malloc(nsz);
    word_t *words = malloc(sizeof(word_t) * (nsz / 2 + 2));
    if (!norm || !words) {
        free(norm);
        free(words);
        return 0;
    }
    es_normalize(text, norm, nsz);

    /* words and punctuation */
    int nw = 0, pause = 1;
    const unsigned char *p = (const unsigned char *)norm;
    while (*p) {
        uint32_t c;
        if (*p < 0x80) {
            c = *p++;
        } else if ((*p & 0xE0) == 0xC0 && p[1]) {
            c = ((uint32_t)(*p & 0x1F) << 6) | (p[1] & 0x3F);
            p += 2;
        } else {
            /* 3- and 4-byte sequences (other scripts, symbols): skip */
            p++;
            while ((*p & 0xC0) == 0x80)
                p++;
            continue;
        }
        c = lower_cp(c);
        if (is_letter_cp(c)) {
            word_t *w = &words[nw];
            w->n = 0;
            w->punct = 0;
            w->pause = pause;
            w->adverb = 0;
            pause = 0;
            for (;;) {
                if (w->n < MAX_WORD)
                    w->w[w->n++] = c;
                if (!*p)
                    break;
                uint32_t d;
                const unsigned char *q = p;
                if (*q < 0x80) {
                    d = *q++;
                } else if ((*q & 0xE0) == 0xC0 && q[1]) {
                    d = ((uint32_t)(*q & 0x1F) << 6) | (q[1] & 0x3F);
                    q += 2;
                } else {
                    break;
                }
                d = lower_cp(d);
                if (d == '\'' && ((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z'))) { /* Brady's */
                    c = lower_cp(*q);
                    p = q + 1;
                    continue;
                }
                if (!is_letter_cp(d))
                    break;
                c = d;
                p = q;
            }
            nw++;
        } else if (c == ',' || c == ';' || c == ':' || c == '.' || c == '!' || c == '?') {
            if (nw && !words[nw - 1].punct && !pause)
                words[nw - 1].punct = (int)c;
            pause = 1;
        } else if (c == 0xBF || c == 0xA1) { /* ¿ ¡ */
            pause = 1;
        }
    }

    out_t o = {cps, max_cps, 0, 0, 0};
    int start = 0;
    for (int i = 0; i < nw; i++) {
        if (words[i].pause)
            o.prev = 0, o.prev_vowel = 0;
        if (o.n > start)
            emit(&o, ' ');
        const word_t *nx = i + 1 < nw ? &words[i + 1] : NULL;
        static const uint32_t MENTE[5] = {'m', 'e', 'n', 't', 'e'};
        if (words[i].n > 7 && !memcmp(words[i].w + words[i].n - 5, MENTE, sizeof MENTE)) {
            word_t base = words[i], tail = words[i];
            base.n -= 5;
            base.punct = 0;
            memcpy(tail.w, MENTE, sizeof MENTE);
            tail.n = 5;
            tail.adverb = 1;
            emit_word(&o, &base, &tail);
            emit_word(&o, &tail, nx);
        } else {
            emit_word(&o, &words[i], nx);
        }
        int pc = words[i].punct;
        if (i == nw - 1 && pc != '.' && pc != '!' && pc != '?')
            pc = '.';
        if (pc) {
            emit(&o, (uint32_t)pc);
            o.prev = 0;
        }
        if ((pc == '.' || pc == '!' || pc == '?') && o.n > start) {
            if (*n_sent < max_sent)
                sent_lens[(*n_sent)++] = o.n - start;
            else if (*n_sent > 0)
                sent_lens[*n_sent - 1] += o.n - start;
            start = o.n;
        }
    }
    free(norm);
    free(words);
    return o.n;
}
